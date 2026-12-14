// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md): the window's side of plugins. The plugins folder read at start
// (core/Plugins.h), the Plugins toolbar tab and Plugins menu built from what the plugins add, the Plugin Manager
// (PlugInManager; typed -PlugInManager for macros and scripts), installing from a folder or a .zip, removing to the
// Trash, the yes / no questions a plugin run asks (core/PluginRun.h), and dnurbs_plugin.py written out for the scripts.

#include "MainWindow.h"

#include <QPointer>
#include <memory>
#include "Language.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QUrl>
#include <set>

#include "CommandButton.h"
#include "NodeEditor.h"
#include "NodeExtras.h"
#include "NodeLibrary.h"
#include "PlaceholderIcon.h"
#include "PluginManager.h"
#include "core/PluginRun.h"
#include "core/Plugins.h"
#include "core/nodes/ScriptNode.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
QStringList disabledPlugins() { return QSettings().value(QStringLiteral("plugins/disabled")).toStringList(); }
}  // namespace

QString MainWindow::pluginsFolder() const
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("plugins"));
}

void MainWindow::installPluginsHooks()
{
    namespace pl = dn::plugins;
    pl::setDnurbsVersion(QCoreApplication::applicationVersion().toStdString());
    // The helper module the scripts import, written next to the plugins (in a folder the scan passes over) when it
    // differs from the one built in.
    const QString helperDir = QDir(pluginsFolder()).filePath(QStringLiteral(".dnurbs"));
    QDir().mkpath(helperDir);
    QFile built(QStringLiteral(":/scripting/dnurbs_plugin.py"));
    const QString helper = QDir(helperDir).filePath(QStringLiteral("dnurbs_plugin.py"));
    if (built.open(QIODevice::ReadOnly)) {
        const QByteArray text = built.readAll();
        QFile cur(helper);
        if (!cur.open(QIODevice::ReadOnly) || cur.readAll() != text) {
            cur.close();
            QFile out(helper);
            if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(text);
        }
    }
    pl::setHelperFolder(helperDir.toStdString());
    pl::setConfirm([this](const std::string& title, const std::string& question) {
        return QMessageBox::question(this, q(title), q(question), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
               QMessageBox::Yes;
    });
    // The registry's file commands, besides the core's own list, need tier Full.
    std::vector<std::string> files;
    for (const QString& n : m_reg.commandNames())
        if (const Command* c = m_reg.commandByName(n); c && c->id.startsWith(QStringLiteral("file."))) files.push_back(c->name.toStdString());
    pl::addFileCommands(files);
    // A link from the node packs window to here (one place for plugins).
    setPluginManagerOpener([this] { showPluginManager(); });
    reloadPlugins(false);
}

void MainWindow::reloadPlugins(bool report)
{
    namespace pl = dn::plugins;
    std::set<std::string> off;
    for (const QString& id : disabledPlugins()) off.insert(id.toStdString());
    const auto list = pl::scanPlugins(pluginsFolder().toStdString(), off, QCoreApplication::applicationVersion().toStdString());
    std::vector<dn::nodes::PluginNodePack> packs;
    int problems = 0;
    for (const pl::Plugin& p : list) {
        problems += int(p.problems.size());
        if (!p.nodePack.empty())
            packs.push_back({p.nodePack, QDir(q(p.folder)).filePath(q(p.manifest.nodes)).toStdString(), p.enabled});
    }
    dn::nodes::setPluginNodePacks(std::move(packs));
    reloadNodePacks();
    if (m_nodeEditor && m_nodeEditor->library()) m_nodeEditor->library()->refresh();
    buildPluginsUi();
    if (report) {
        int on = 0;
        for (const pl::Plugin& p : list) on += p.enabled && p.loaded ? 1 : 0;
        say(qtr("Plugins: %1 installed, %2 on, %3 problems.", int(list.size()), on, problems));
    }
}

void MainWindow::runPluginCommand(const QString& name)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    m_prompt->setText(name);
    runTypedCommand();
}

void MainWindow::buildPluginsUi()
{
    namespace pl = dn::plugins;
    struct Item {
        QString name, label, tip, icon;
        bool toolbar, menu;
    };
    std::vector<Item> items;
    for (const pl::Plugin& p : pl::plugins()) {
        if (!p.loaded || !p.enabled) continue;
        for (const pl::PluginCommand& c : p.manifest.commands) {
            if (std::find(p.commands.begin(), p.commands.end(), c.name) == p.commands.end()) continue;
            items.push_back({q(c.name), q(c.label), q(c.tooltip),
                             c.icon.empty() ? QString() : QDir(q(p.folder)).filePath(q(c.icon)), c.toolbar, c.menu});
        }
    }
    auto iconOf = [](const Item& it) {
        if (!it.icon.isEmpty() && QFileInfo::exists(it.icon)) return QIcon(it.icon);
        return PlaceholderIcon::forCommand(QString(), it.name, true);
    };
    // ---- the Plugins menu, before the Window menu; shown only when a plugin puts something in it
    if (!m_pluginsMenu) {
        m_pluginsMenu = new QMenu(qtr("Plugins"), this);
        QMenu* window = m_menus.value(QStringLiteral("menu.window"));
        if (window) menuBar()->insertMenu(window->menuAction(), m_pluginsMenu);
        else menuBar()->addMenu(m_pluginsMenu);
    }
    m_pluginsMenu->clear();
    for (const Item& it : items) {
        if (!it.menu) continue;
        QAction* a = m_pluginsMenu->addAction(iconOf(it), it.label, this, [this, n = it.name] { runPluginCommand(n); });
        a->setToolTip(it.tip);
        a->setMenuRole(QAction::NoRole);
    }
    const bool menuItems = !m_pluginsMenu->isEmpty();
    if (menuItems) m_pluginsMenu->addSeparator();
    m_pluginsMenu->addAction(qtr("Plugin Manager..."), this, [this] { showPluginManager(); })->setMenuRole(QAction::NoRole);
    m_pluginsMenu->menuAction()->setVisible(menuItems);

    // ---- the Plugins toolbar tab, at the end; there only when a plugin puts a button on it
    if (!m_toolTabs) return;
    auto* rows = m_toolTabs->parentWidget() ? m_toolTabs->parentWidget()->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly)
                                            : nullptr;
    if (!rows) return;
    if (m_pluginsRow) {
        const int at = rows->indexOf(m_pluginsRow);
        if (at >= 0) {
            if (m_toolTabs->currentIndex() == at) m_toolTabs->setCurrentIndex(0);
            m_toolTabs->removeTab(at);
            rows->removeWidget(m_pluginsRow);
        }
        m_pluginsRow->deleteLater();
        m_pluginsRow = nullptr;
    }
    std::vector<Item> buttons;
    for (const Item& it : items)
        if (it.toolbar) buttons.push_back(it);
    if (buttons.empty()) return;
    m_pluginsRow = new QWidget;
    m_pluginsRow->setObjectName(QStringLiteral("pluginsToolbar"));
    auto* h = new QHBoxLayout(m_pluginsRow);
    h->setContentsMargins(0, 2, 0, 2);
    h->setSpacing(1);
    for (const Item& it : buttons) {
        auto* b = new CommandButton(it.name, QString(), it.tip.isEmpty() ? it.label : it.tip, m_pluginsRow);
        b->setIcon(iconOf(it));
        connect(b, &CommandButton::actionRequested, this, [this, n = it.name] { runPluginCommand(n); });
        h->addWidget(b);
    }
    auto* manager = new CommandButton(QStringLiteral("PlugInManager"), QStringLiteral("view.plug_in_manager"), qtr("Plugin Manager"),
                                      m_pluginsRow);
    connect(manager, &CommandButton::actionRequested, this, [this] { showPluginManager(); });
    h->addSpacing(8);
    h->addWidget(manager);
    h->addStretch(1);
    rows->addWidget(m_pluginsRow);
    m_toolTabs->addTab(qtr("Plugins"));
}

bool MainWindow::installPluginFrom(const QString& path, bool ask, QString* error)
{
    namespace pl = dn::plugins;
    QString from = path;
    QTemporaryDir unpacked;
    if (QFileInfo(path).isFile() && path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
        // The system's own unpacker; the folder goes when this ends.
        if (!unpacked.isValid() ||
#ifdef Q_OS_WIN  // its own tar, which reads zip too (Windows 10 1803 and later)
            QProcess::execute(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows")) + QStringLiteral("/System32/tar.exe"),
                              {QStringLiteral("-xf"), path, QStringLiteral("-C"), unpacked.path()}) != 0) {
#else
            QProcess::execute(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("-x"), QStringLiteral("-k"), path, unpacked.path()}) != 0) {
#endif
            if (error) *error = qtr("%1 could not be unpacked.", path);
            return false;
        }
        from = unpacked.path();
    }
    const std::string root = pl::pluginRoot(from.toStdString());
    pl::Manifest m;
    std::vector<std::string> problems;
    if (root.empty() || !pl::readManifestAt(root, m, problems)) {
        if (error)
            *error = root.empty() ? qtr("No plugin.json was found in %1.", path)
                                  : qtr("%1: %2", path, problems.empty() ? QString() : q(problems.front()));
        return false;
    }
    const bool there = QFileInfo::exists(QDir(pluginsFolder()).filePath(q(m.id)));
    if (ask) {
        QStringList adds;
        for (const pl::PluginCommand& c : m.commands) adds << c.name.c_str();
        QString text = qtr("Install %1 %2%3?", q(m.name), q(m.version), m.author.empty() ? QString() : qtr(" by %1", q(m.author)));
        text += QStringLiteral("\n\n") + qtr("Tier: %1. %2", q(pl::tierTitle(m.tier)), q(pl::tierSummary(m.tier)));
        if (!adds.isEmpty()) text += QStringLiteral("\n") + qtr("Commands: %1", adds.join(QStringLiteral(", ")));
        if (!m.nodes.empty()) text += QStringLiteral("\n") + qtr("It adds node kinds too.");
        text += QStringLiteral("\n\n") + qtr("Its Python code runs with your rights: install only plugins you trust.");
        if (there) text += QStringLiteral("\n\n") + qtr("A plugin with the id %1 is installed already; it will be replaced.", q(m.id));
        if (QMessageBox::question(this, qtr("Install Plugin"), text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) !=
            QMessageBox::Yes)
            return false;
    }
    std::string why;
    const std::string id = pl::installPlugin(root, pluginsFolder().toStdString(), true, &why);
    if (id.empty()) {
        if (error) *error = q(why);
        return false;
    }
    reloadPlugins(false);
    say(qtr("PlugInManager: %1 %2 installed (tier %3).", q(m.name), q(m.version), q(pl::tierTitle(m.tier))));
    return true;
}

bool MainWindow::removePlugin(const QString& id, bool ask)
{
    const dn::plugins::Plugin* p = dn::plugins::findPlugin(id.toStdString());
    if (!p) return false;
    const QString folder = q(p->folder), name = q(p->manifest.name);
    if (ask && QMessageBox::question(this, qtr("Remove Plugin"), qtr("Move the plugin %1 to the Trash?", name),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return false;
    if (!QFile::moveToTrash(folder)) {
        say(qtr("PlugInManager: %1 could not be moved to the Trash.", folder));
        return false;
    }
    reloadPlugins(false);
    say(qtr("PlugInManager: %1 moved to the Trash.", name));
    return true;
}

void MainWindow::setPluginEnabled(const QString& id, bool on)
{
    QStringList off = disabledPlugins();
    off.removeAll(id);
    if (!on) off << id;
    QSettings().setValue(QStringLiteral("plugins/disabled"), off);
    reloadPlugins(false);
    say(on ? qtr("PlugInManager: %1 turned on.", id) : qtr("PlugInManager: %1 turned off.", id));
}

void MainWindow::showPluginManager()
{
    QDir().mkpath(pluginsFolder());
    PluginManagerActions a;
    a.folder = pluginsFolder();
    // Card 77G: the dialog lives on its own (opened without holding a control-channel request), so its buttons find it
    // through a shared guarded pointer, not a local.
    auto dlgHolder = std::make_shared<QPointer<PluginManagerDialog>>();
    a.installFolder = [this, dlgHolder] {
        PluginManagerDialog* dlg = *dlgHolder;
        const QString f = QFileDialog::getExistingDirectory(dlg, qtr("A plugin's folder (holding plugin.json)"));
        if (f.isEmpty()) return;
        QString error;
        if (!installPluginFrom(f, true, &error) && !error.isEmpty()) QMessageBox::warning(dlg, qtr("Install Plugin"), error);
    };
    a.installZip = [this, dlgHolder] {
        PluginManagerDialog* dlg = *dlgHolder;
        const QString f = QFileDialog::getOpenFileName(dlg, qtr("A plugin as a .zip"), QString(), qtr("Zip files (*.zip)"));
        if (f.isEmpty()) return;
        QString error;
        if (!installPluginFrom(f, true, &error) && !error.isEmpty()) QMessageBox::warning(dlg, qtr("Install Plugin"), error);
    };
    a.reload = [this] { reloadPlugins(true); };
    a.openFolder = [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(pluginsFolder())); };
    a.openNodePacks = [this] { runNodesCommand(QStringLiteral("NodePluginList")); };
    a.remove = [this](const QString& id) { removePlugin(id, true); };
    a.setEnabled = [this](const QString& id, bool on) { setPluginEnabled(id, on); };
    auto* d = new PluginManagerDialog(a, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("PlugInManager"));
    *dlgHolder = d;
    if (scriptDriven()) d->show();  // card 77G: the control channel or a macro: shown, the request not held
    else d->exec();
}

bool MainWindow::runPluginsCommand(const QString& text)
{
    namespace pl = dn::plugins;
    const QString name = text.section(u' ', 0, 0).trimmed();
    if (name.compare(QStringLiteral("PlugInManager"), Qt::CaseInsensitive) == 0 ||
        name.compare(QStringLiteral("_PlugInManager"), Qt::CaseInsensitive) == 0) {
        if (text.section(u' ', 1).trimmed().isEmpty() && !aiOrigin()) {  // card 77G: the control channel opens it too
            showPluginManager();
            return true;
        }
        // Card 39M2c: an AI client gets the typed form's list (the window is for a person).
        if (text.section(u' ', 1).trimmed().isEmpty())
            say(qtr("PlugInManager: no window opened; the typed form: -PlugInManager List | Install <folder or .zip> | "
                    "Remove <id> | On <id> | Off <id> | Reload | Folder."));
    } else if (name.compare(QStringLiteral("-PlugInManager"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    // The typed form (macros, scripts): -PlugInManager List | Install <folder or .zip> | Remove <id> | On <id> | Off <id> |
    // Reload | Folder. No window and no questions: typing it is the answer.
    const QStringList words = QProcess::splitCommand(text.section(u' ', 1));
    const QString verb = words.value(0).toLower(), arg = words.mid(1).join(u' ');
    if (verb.isEmpty() || verb == u"list") {
        QStringList lines;
        for (const pl::Plugin& p : pl::plugins()) {
            QString l = qtr("%1 %2 (%3, tier %4, %5)", q(p.manifest.name), q(p.manifest.version), q(p.manifest.id),
                            q(pl::tierTitle(p.manifest.tier)), p.enabled ? qtr("on") : qtr("off"));
            if (!p.commands.empty()) {
                QStringList cs;
                for (const std::string& c : p.commands) cs << q(c);
                l += QStringLiteral(": ") + cs.join(QStringLiteral(", "));
            }
            for (const std::string& pr : p.problems) l += QStringLiteral("\n    ") + q(pr);
            lines << l;
        }
        say(lines.isEmpty() ? qtr("PlugInManager: no plugins are installed (%1).", pluginsFolder())
                            : qtr("PlugInManager: %1 plugins", int(lines.size())) + QStringLiteral("\n  ") + lines.join(QStringLiteral("\n  ")));
        return true;
    }
    if (verb == u"install") {
        QString error;
        if (arg.isEmpty()) say(qtr("PlugInManager Install: give a plugin's folder or a .zip."));
        else if (!installPluginFrom(QDir::cleanPath(arg.startsWith(u'~') ? QDir::homePath() + arg.mid(1) : arg), false, &error))
            say(qtr("PlugInManager: not installed: %1", error));
        return true;
    }
    if (verb == u"remove" || verb == u"on" || verb == u"off") {
        if (!pl::findPlugin(arg.toStdString())) {
            say(qtr("PlugInManager: no plugin has the id \"%1\".", arg));
            return true;
        }
        if (verb == u"remove") removePlugin(arg, false);
        else setPluginEnabled(arg, verb == u"on");
        return true;
    }
    if (verb == u"reload") {
        reloadPlugins(true);
        return true;
    }
    if (verb == u"folder") {
        say(qtr("PlugInManager: plugins folder %1", pluginsFolder()));
        return true;
    }
    say(qtr("PlugInManager: List, Install, Remove, On, Off, Reload or Folder."));
    return true;
}

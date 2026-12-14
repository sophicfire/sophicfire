// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Registry.h"

#include <QSet>
#include <functional>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QCoreApplication>

namespace {
// The interface's language (docs/commands/languages.md), as Language.h's qtr; this file is also built into a test of its
// own without the window, where the English shows.
QString qtr(const char* source) { return QCoreApplication::translate("DNURBS", source); }
}  // namespace

namespace {

std::optional<QJsonObject> readJson(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("cannot open %1").arg(path);
        return std::nullopt;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, pe.errorString());
        return std::nullopt;
    }
    return doc.object();
}

CommandStatus parseStatus(const QString& s)
{
    if (s == u"done") return CommandStatus::Done;
    if (s == u"partial") return CommandStatus::Partial;
    if (s == u"system") return CommandStatus::System;
    if (s == u"skip") return CommandStatus::Skip;
    return CommandStatus::Planned;
}

// Card 58E: the commands of the domains the user dropped (data/mcp/paused_domains.json, a domain with hidden_in_ui true;
// built in as generated/core/PausedDomainsData.inc, or DNURBS_PAUSED_DOMAINS_FILE's file as core/PausedDomains.cpp reads
// it): by registry id. This file reads it itself, as it is also built into tests without the core.
QSet<QString> uiHiddenCommandIds()
{
    QByteArray text(
#include "core/PausedDomainsData.inc"
    );
    if (const QByteArray path = qgetenv("DNURBS_PAUSED_DOMAINS_FILE"); !path.isEmpty()) {
        QFile f(QString::fromLocal8Bit(path));
        if (f.open(QIODevice::ReadOnly)) text = f.readAll();
    }
    QSet<QString> out;
    for (const auto& dv : QJsonDocument::fromJson(text).object().value(QStringLiteral("domains")).toArray()) {
        const QJsonObject d = dv.toObject();
        if (!d.value(QStringLiteral("hidden_in_ui")).toBool()) continue;
        for (const auto& c : d.value(QStringLiteral("commands")).toArray())
            if (const QString id = c.toObject().value(QStringLiteral("id")).toString(); !id.isEmpty()) out.insert(id);
    }
    return out;
}

QStringList toStringList(const QJsonValue& v)
{
    QStringList out;
    for (const auto& x : v.toArray()) out << x.toString();
    return out;
}

}  // namespace

bool Registry::load(const QString& dir, QString* error)
{
    const auto commands = readJson(dir + "/commands.json", error);
    const auto actions = readJson(dir + "/actions.json", error);
    const auto layout = readJson(dir + "/layouts/default.json", error);
    if (!commands || !actions || !layout) return false;

    for (const auto& v : (*commands)["commands"].toArray()) {
        const QJsonObject o = v.toObject();
        Command c{o["id"].toString(), o["name"].toString(), parseStatus(o["status"].toString()),
                  o["provisional"].toBool()};
        m_byName.insert(c.name.toLower(), c.id);
        m_commands.insert(c.id, c);
    }
    for (const auto& v : (*actions)["actions"].toArray()) {
        const QJsonObject o = v.toObject();
        Action a{o["id"].toString(), o["command"].toString(), o["args"].toString(), std::nullopt};
        if (o.contains("status")) a.status = parseStatus(o["status"].toString());
        m_actions.insert(a.id, a);
    }

    const QJsonObject& L = *layout;
    m_fullLayout.id = L["id"].toString();
    m_fullLayout.appName = L["app_name"].toString();
    m_fullLayout.menubar = toStringList(L["menubar"]);
    m_fullLayout.toolbarTabs = toStringList(L["toolbar_tabs"]);
    m_fullLayout.viewports = toStringList(L["viewports"]);
    m_fullLayout.statusToggles = toStringList(L["status_toggles"]);
    for (const auto& v : L["sidebar_tabs"].toArray()) {
        const QJsonObject o = v.toObject();
        m_fullLayout.sidebarTabs.push_back({o["label"].toString(), o["toolbar"].toString(), o["columns"].toInt(2)});
    }

    for (const auto& v : L["menus"].toArray()) {
        const QJsonObject o = v.toObject();
        Menu m{o["id"].toString(), o["label"].toString(), {}, o["order_verified"].toBool(true)};
        for (const auto& iv : o["items"].toArray()) {
            const QJsonObject it = iv.toObject();
            MenuItem item;
            item.label = it["label"].toString();
            if (it["separator"].toBool()) {
                item.kind = MenuItem::Separator;
            } else if (it.contains("submenu")) {
                item.kind = MenuItem::Submenu;
                item.target = it["submenu"].toString();
            } else if (it.contains("system")) {
                item.kind = MenuItem::System;
                item.target = it["system"].toString();
            } else if (it.contains("dynamic")) {
                item.kind = MenuItem::Dynamic;
                item.target = it["dynamic"].toString();
            } else {
                item.kind = MenuItem::CommandItem;
                item.target = it["action"].toString();
            }
            m.items.push_back(item);
        }
        m_fullMenus.insert(m.id, m);
    }

    for (const auto& v : L["toolbars"].toArray()) {
        const QJsonObject o = v.toObject();
        Toolbar t{o["id"].toString(), o["label"].toString(), {}};
        for (const auto& bv : o["buttons"].toArray()) {
            const QJsonObject b = bv.toObject();
            t.buttons.push_back({b["left"].toString(), b["right"].toString(), b["label"].toString(),
                                 b["right_label"].toString(), b["flyout"].toString(), b["separator_before"].toBool(), b["caption"].toString()});
        }
        m_fullToolbars.insert(t.id, t);
    }
    buildShown();
    return true;
}

const Menu* Registry::menu(const QString& id) const
{
    auto it = m_menus.constFind(id);
    return it == m_menus.cend() ? nullptr : &*it;
}

const Toolbar* Registry::toolbar(const QString& id) const
{
    auto it = m_toolbars.constFind(id);
    return it == m_toolbars.cend() ? nullptr : &*it;
}

const Menu* Registry::layoutMenu(const QString& id) const
{
    auto it = m_fullMenus.constFind(id);
    return it == m_fullMenus.cend() ? nullptr : &*it;
}

const Toolbar* Registry::layoutToolbar(const QString& id) const
{
    auto it = m_fullToolbars.constFind(id);
    return it == m_fullToolbars.cend() ? nullptr : &*it;
}

bool Registry::isSkipped(const QString& actionId) const
{
    if (actionId.isEmpty()) return false;
    if (const Command* c = commandForAction(actionId); c && c->status == CommandStatus::Skip) return true;
    const Action* a = action(actionId);
    return a && a->status == CommandStatus::Skip;
}

bool Registry::isHiddenInUi(const QString& actionId) const
{
    if (isSkipped(actionId)) return true;
    const Command* c = commandForAction(actionId);
    return c && m_uiHidden.contains(c->id);
}

void Registry::buildShown()
{
    m_uiHidden = uiHiddenCommandIds();
    // Batch 32E (docs/commands/ai_native_features.md): the layout without the skipped commands. Only what was emptied
    // by taking them out goes; a toolbar or menu the layout leaves empty (its contents not sorted out yet) stays as it is.
    auto realItems = [](const Menu& m) {
        for (const MenuItem& it : m.items)
            if (it.kind != MenuItem::Separator) return true;
        return false;
    };
    // Buttons: one whose left click is skipped goes (its right click, when that one is made, takes its place); a skipped
    // right click is dropped; a gap before a button taken out moves to the next button kept.
    for (const Toolbar& full : m_fullToolbars) {
        Toolbar t{full.id, full.label, {}};
        bool gap = false;
        for (ToolButtonDef b : full.buttons) {
            gap = gap || b.separatorBefore;
            if (isHiddenInUi(b.right)) b.right.clear(), b.rightLabel.clear();
            if (isHiddenInUi(b.left)) {
                if (b.right.isEmpty()) continue;
                b.left = b.right, b.label = b.rightLabel;
                b.right.clear(), b.rightLabel.clear();
            }
            b.separatorBefore = gap && !t.buttons.isEmpty();
            gap = false;
            t.buttons.push_back(b);
        }
        if (t.buttons.isEmpty() && !full.buttons.isEmpty()) continue;
        m_toolbars.insert(t.id, t);
    }
    for (const Menu& full : m_fullMenus) {
        Menu m = full;
        m.items.clear();
        for (const MenuItem& it : full.items)
            if (!(it.kind == MenuItem::CommandItem && isHiddenInUi(it.target))) m.items.push_back(it);
        m_menus.insert(m.id, m);
    }
    // Emptied toolbars take their flyout corners with them; emptied menus their submenu items, which can empty the menu
    // holding them: until nothing more changes.
    for (bool changed = true; changed;) {
        changed = false;
        for (Toolbar& t : m_toolbars)
            for (ToolButtonDef& b : t.buttons)
                if (!b.flyout.isEmpty() && m_fullToolbars.contains(b.flyout) && !m_toolbars.contains(b.flyout)) {
                    b.flyout.clear();
                    changed = true;
                }
        for (auto it = m_menus.begin(); it != m_menus.end();) {
            Menu& m = *it;
            for (int k = 0; k < m.items.size(); ++k)
                if (m.items[k].kind == MenuItem::Submenu && m_fullMenus.contains(m.items[k].target) &&
                    !m_menus.contains(m.items[k].target)) {
                    m.items.remove(k--);
                    changed = true;
                }
            if (!realItems(m) && realItems(m_fullMenus[m.id])) {
                it = m_menus.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    // Separators: none first or last, never two together.
    for (Menu& m : m_menus) {
        QVector<MenuItem> items;
        for (const MenuItem& it : m.items) {
            if (it.kind == MenuItem::Separator && (items.isEmpty() || items.back().kind == MenuItem::Separator)) continue;
            items.push_back(it);
        }
        while (!items.isEmpty() && items.back().kind == MenuItem::Separator) items.removeLast();
        m.items = items;
    }

    m_layout = m_fullLayout;
    auto kept = [](const QStringList& ids, const auto& shown, const auto& full) {
        QStringList out;
        for (const QString& id : ids)
            if (shown.contains(id) || !full.contains(id)) out << id;
        return out;
    };
    m_layout.menubar = kept(m_fullLayout.menubar, m_menus, m_fullMenus);
    m_layout.toolbarTabs = kept(m_fullLayout.toolbarTabs, m_toolbars, m_fullToolbars);
    m_layout.sidebarTabs.clear();
    for (const SidebarTab& s : m_fullLayout.sidebarTabs)
        if (m_toolbars.contains(s.toolbar) || !m_fullToolbars.contains(s.toolbar)) m_layout.sidebarTabs.push_back(s);
}

const Action* Registry::action(const QString& id) const
{
    auto it = m_actions.constFind(id);
    return it == m_actions.cend() ? nullptr : &*it;
}

const Command* Registry::command(const QString& id) const
{
    auto it = m_commands.constFind(id);
    return it == m_commands.cend() ? nullptr : &*it;
}

const Command* Registry::commandForAction(const QString& actionId) const
{
    // A plain command needs no entry in actions.json: its action id is the command id.
    if (const Action* a = action(actionId)) return command(a->command);
    return command(actionId);
}

CommandStatus Registry::actionStatus(const QString& actionId) const
{
    const Command* c = commandForAction(actionId);
    if (!c) return CommandStatus::Planned;
    const Action* a = action(actionId);
    if (!a || a->args.isEmpty()) return c->status;
    return a->status.value_or(CommandStatus::Planned);
}

QString Registry::iconId(const QString& actionId) const
{
    const Action* a = action(actionId);
    if (a && !a->args.isEmpty()) return a->id;
    const Command* c = commandForAction(actionId);
    return c ? c->id : actionId;
}

const Command* Registry::commandByName(const QString& typedName) const
{
    QString name = typedName.trimmed();
    if (name.startsWith(u'_') || name.startsWith(u'-')) name.remove(0, 1);
    auto it = m_byName.constFind(name.toLower());
    return it == m_byName.cend() ? nullptr : command(*it);
}

QString Registry::commandLabel(const QString& commandId) const
{
    if (m_labels.isEmpty()) {
        // A plain action has the command's own id; menu items first (their words are the fullest), then buttons.
        // (A plain command's menu item or button names the command's id itself, which is not in the actions table.)
        auto plain = [&](const QString& actionId) -> QString {
            if (const Action* a = action(actionId)) return a->args.isEmpty() ? a->command : QString();
            return command(actionId) ? actionId : QString();
        };
        for (const Menu& m : m_fullMenus)
            for (const MenuItem& it : m.items)
                if (it.kind == MenuItem::CommandItem && !it.label.isEmpty())
                    if (const QString id = plain(it.target); !id.isEmpty() && !m_labels.contains(id)) m_labels.insert(id, it.label);
        for (const Toolbar& t : m_fullToolbars)
            for (const ToolButtonDef& b : t.buttons)
                if (const QString id = plain(b.left); !id.isEmpty() && !b.label.isEmpty() && !m_labels.contains(id))
                    m_labels.insert(id, b.label);
        if (m_labels.isEmpty()) m_labels.insert(QString(), QString());  // looked once
    }
    return m_labels.value(commandId);
}

QStringList Registry::commandMenuPath(const QString& commandId) const
{
    if (m_menuPaths.isEmpty()) {
        // The layout file's menus (batch 32E: a skipped command keeps the menu path it would have).
        // Down from the menu bar, the first (shortest-found) path to each command kept.
        QStringList path;
        QSet<QString> seen;
        std::function<void(const QString&)> walk = [&](const QString& menuId) {
            const Menu* m = layoutMenu(menuId);
            if (!m || seen.contains(menuId)) return;
            seen.insert(menuId);
            path << m->label;
            for (const MenuItem& it : m->items) {
                if (it.kind == MenuItem::Submenu) walk(it.target);
                else if (it.kind == MenuItem::CommandItem) {
                    const Action* a = action(it.target);
                    const QString id = a ? (a->args.isEmpty() ? a->command : QString()) : (command(it.target) ? it.target : QString());
                    if (!id.isEmpty() && !m_menuPaths.contains(id)) m_menuPaths.insert(id, path + QStringList{it.label});
                    if (!id.isEmpty()) m_allMenuPaths[id].append(path + QStringList{it.label});
                }
            }
            path.removeLast();
        };
        for (const QString& top : m_fullLayout.menubar) walk(top);
        if (m_menuPaths.isEmpty()) m_menuPaths.insert(QString(), {});  // looked once
    }
    return m_menuPaths.value(commandId);
}

QList<QStringList> Registry::commandMenuPaths(const QString& commandId) const
{
    commandMenuPath(commandId);  // fills both
    return m_allMenuPaths.value(commandId);
}

QStringList Registry::commandNames() const
{
    QStringList out;
    for (const auto& c : m_commands) out << c.name;
    out.sort(Qt::CaseInsensitive);
    return out;
}

QStringList Registry::workingCommandNames() const
{
    QStringList out;
    for (const auto& c : m_commands)
        if (c.status == CommandStatus::Done || c.status == CommandStatus::Partial) out << c.name;
    return out;
}

int Registry::countWithStatus(CommandStatus s) const
{
    int n = 0;
    for (const auto& c : m_commands) n += (c.status == s);
    return n;
}

Registry::ButtonCount Registry::toolbarButtonCount() const
{
    ButtonCount n;
    QSet<QString> seen;
    for (const Toolbar& t : m_toolbars)
        for (const ToolButtonDef& b : t.buttons)
            for (const QString& id : {b.left, b.right}) {
                if (id.isEmpty() || seen.contains(id)) continue;
                seen.insert(id);
                ++n.all;
                const CommandStatus s = actionStatus(id);
                if (s != CommandStatus::Done && s != CommandStatus::Partial && s != CommandStatus::System) ++n.notWorking;
            }
    return n;
}

QString Registry::statusText(CommandStatus s)
{
    switch (s) {
    case CommandStatus::Planned: return qtr("Not implemented yet");
    case CommandStatus::Partial: return qtr("Partly implemented");
    case CommandStatus::Done: return qtr("Implemented");
    case CommandStatus::System: return qtr("Provided by the system");
    case CommandStatus::Skip: return qtr("Not planned");
    }
    return {};
}

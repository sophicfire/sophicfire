// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Command registry: commands, actions (command + options) and one interface layout.
// The interface is built entirely from this data; see 命令注册表设计.md.

#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

enum class CommandStatus { Planned, Partial, Done, System, Skip };

struct Command {
    QString id;      // permanent internal id, e.g. "curve.line"
    QString name;    // what the user types, e.g. "Line"
    CommandStatus status = CommandStatus::Planned;
    bool provisional = false;  // id derived from menu wording; confirm before implementing
};

struct Action {
    QString id;       // command id, or command id + "." + option slug
    QString command;  // command id
    QString args;     // raw option text, e.g. "World Top"; empty for a plain command
    // Whether this way of running the command works, checked one by one; unset: not checked yet.
    std::optional<CommandStatus> status;
};

struct MenuItem {
    enum Kind { CommandItem, Submenu, Separator, System, Dynamic } kind = CommandItem;
    QString label;
    QString target;  // action id, submenu id, system role or dynamic list key
};

struct Menu {
    QString id;
    QString label;
    QVector<MenuItem> items;
    bool orderVerified = true;
};

struct ToolButtonDef {
    QString left, right;            // action ids; right may be empty
    QString label, rightLabel;      // tooltip text
    QString flyout;                 // toolbar id opened by the corner triangle; may be empty
    bool separatorBefore = false;   // a gap on the toolbar before this button
    QString caption;                // its name shown beside the icon; may be empty (a tab's main way in)
};

struct Toolbar {
    QString id;
    QString label;
    QVector<ToolButtonDef> buttons;
};

struct SidebarTab {
    QString label;
    QString toolbar;
    int columns = 2;
};

struct Layout {
    QString id;
    QString appName;
    QStringList menubar;
    QStringList toolbarTabs;
    QVector<SidebarTab> sidebarTabs;
    QStringList viewports;
    QStringList statusToggles;
};

class Registry {
public:
    // dir is a resource path (":/registry") or a directory on disk.
    bool load(const QString& dir, QString* error);

    // Batch 32E (docs/commands/ai_native_features.md): what the interface shows. The menus, toolbars and tabs of the
    // layout without the commands DNURBS does not make (status skip: rendering, materials, lights, animation): their
    // menu items and buttons are left out, a toolbar or menu left with nothing is not there (nor its tab, its flyout
    // corner or its submenu item), and the separators around what was taken out are merged. Every place that builds
    // the interface (menus, the toolbar tabs, the left toolbar, flyouts, WhereIs) reads these.
    const Layout& layout() const { return m_layout; }
    const Menu* menu(const QString& id) const;
    const Toolbar* toolbar(const QString& id) const;
    // The layout file as written, skipped commands included (their places stay there: a command changed from skip to
    // planned or done shows again where it was).
    const Layout& fullLayout() const { return m_fullLayout; }
    const Menu* layoutMenu(const QString& id) const;
    const Toolbar* layoutToolbar(const QString& id) const;
    // A command DNURBS does not make (its command's status is skip, or this way of running it is marked skip).
    bool isSkipped(const QString& actionId) const;
    // Card 58E: skipped, or a command of a domain the user dropped (data/mcp/paused_domains.json hidden_in_ui): not
    // shown in menus, on buttons or tabs (the shown layout leaves it out; typed, it still runs).
    bool isHiddenInUi(const QString& actionId) const;
    const Action* action(const QString& id) const;
    QStringList toolbarIds() const { return m_toolbars.keys(); }  // the toolbars shown (card B-A: a flyout button's own)
    const Command* command(const QString& id) const;
    const Command* commandForAction(const QString& actionId) const;
    const Command* commandByName(const QString& typedName) const;
    // How far an action works: a plain command's own status; a command with options (e.g. Circle,
    // 3Point) only what was recorded for that action, Planned until it has been checked.
    CommandStatus actionStatus(const QString& actionId) const;
    // The icon file id for an action: the command's for a plain command, the action's own otherwise.
    QString iconId(const QString& actionId) const;

    QStringList commandNames() const;
    // Names of the commands that work (done or partly done), for matching what is typed.
    QStringList workingCommandNames() const;
    int commandCount() const { return int(m_commands.size()); }
    int countWithStatus(CommandStatus s) const;
    // Card B-B (docs/commands/buttons_finish.md): the buttons of the toolbars the interface shows, each action once (left
    // and right clicks), and how many of them do nothing yet. A button that runs a command with options (Circle 3Point)
    // goes by that action's own status (none recorded: planned); a plain command's by the command's. Partly done works.
    struct ButtonCount {
        int all = 0, notWorking = 0;
    };
    ButtonCount toolbarButtonCount() const;

    static QString statusText(CommandStatus s);

    // ---- Batch 21, nodes card (docs/commands/nodes.md): every command (any order), and the words a menu item or toolbar
    // button shows for a command run plainly ("Extrude Curve" for surface.extrude_crv; empty when none does), which the
    // interface's language translates. The node editor's search uses both.
    QList<Command> commands() const { return m_commands.values(); }
    QString commandLabel(const QString& commandId) const;
    // The menu path to a command run plainly, top menu first ({"Surface", "Extrude Curve", "Straight"}); empty when no
    // menu has it. The node library shows it and searches its words (修正 2026-11-18).
    QStringList commandMenuPath(const QString& commandId) const;
    // Batch 31C: every menu path to the command (a command in two menus, as Pipe in SubD and Solid), the first one first.
    QList<QStringList> commandMenuPaths(const QString& commandId) const;

private:
    void buildShown();  // batch 32E: m_menus, m_toolbars and m_layout from the m_full* ones

    mutable QHash<QString, QString> m_labels;  // commandLabel's, filled on first use
    mutable QHash<QString, QStringList> m_menuPaths;  // commandMenuPath's, filled on first use
    mutable QHash<QString, QList<QStringList>> m_allMenuPaths;  // commandMenuPaths' (batch 31C)
    QHash<QString, Command> m_commands;
    QHash<QString, QString> m_byName;  // lower-case name -> id
    QHash<QString, Action> m_actions;
    QHash<QString, Menu> m_menus;        // shown (batch 32E)
    QHash<QString, Toolbar> m_toolbars;  // shown
    Layout m_layout;                     // shown
    QHash<QString, Menu> m_fullMenus;    // as in the layout file
    QHash<QString, Toolbar> m_fullToolbars;
    Layout m_fullLayout;
    QSet<QString> m_uiHidden;  // card 58E: command ids of the dropped domains
};

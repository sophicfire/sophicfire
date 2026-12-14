// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "WhereIs.h"

#include <QHash>
#include <QSet>

#include "Registry.h"

namespace {

constexpr int kMaxDepth = 5;  // buttons on the way, the last included

bool isCommand(const Registry& reg, const QString& actionId, const QString& commandId)
{
    if (actionId.isEmpty()) return false;
    const Command* c = reg.commandForAction(actionId);
    return c && c->id == commandId;
}

// What a button is called: the command of its left click, else the layout's own words.
QString buttonName(const Registry& reg, const ToolButtonDef& b)
{
    if (const Command* c = reg.commandForAction(b.left)) return c->name;
    return b.label.isEmpty() ? b.left : b.label;
}

QString toolbarLabel(const Registry& reg, const QString& id)
{
    const Toolbar* t = reg.toolbar(id);
    return t && !t->label.isEmpty() ? t->label : id;
}

void findInMenu(const Registry& reg, const QString& menuId, QStringList ids, QStringList labels, const QString& commandId,
                QVector<WherePlace>& out, QSet<QString>& seen)
{
    const Menu* m = reg.menu(menuId);
    if (!m || seen.contains(menuId)) return;
    seen.insert(menuId);
    ids << menuId;
    labels << m->label;
    for (const MenuItem& item : m->items) {
        if (item.kind == MenuItem::Submenu) {
            findInMenu(reg, item.target, ids, labels, commandId, out, seen);
        } else if (item.kind == MenuItem::CommandItem && isCommand(reg, item.target, commandId)) {
            WherePlace p;
            p.kind = WherePlace::Kind::Menu;
            p.actionId = item.target;
            p.menus = ids;
            p.item = item.label;
            p.text = QStringLiteral("Menu: ") + labels.join(QStringLiteral(" > ")) + QStringLiteral(" > ") + item.label;
            p.brief = labels.join(QStringLiteral(" ▸ "));
            out.push_back(p);
        }
    }
}

}  // namespace

QVector<WherePlace> wherePlaces(const Registry& reg, const QString& commandId)
{
    QVector<WherePlace> out;
    QSet<QString> seenMenus;
    for (const QString& id : reg.layout().menubar) findInMenu(reg, id, {}, {}, commandId, out, seenMenus);

    // Buttons: breadth first from the left toolbar's tabs and the tabs along the top, so each toolbar is reached the
    // shortest way (the left toolbar first: it is always in view).
    struct Way {
        WherePlace::Root root;
        int rootIndex;
        QString toolbar;
        QVector<QPair<QString, int>> steps;  // the buttons opened to get here
        QString words, brief;
    };
    QVector<Way> queue;
    QSet<QString> seen;
    const auto& side = reg.layout().sidebarTabs;
    for (int i = 0; i < side.size(); ++i) {
        const QString name = side[i].label == u"Main" ? QStringLiteral("Left toolbar")
                                                       : QStringLiteral("Left toolbar (%1)").arg(side[i].label);
        queue.push_back({WherePlace::Root::Side, i, side[i].toolbar, {}, name, name});
    }
    const auto& tabs = reg.layout().toolbarTabs;
    for (int i = 0; i < tabs.size(); ++i) {
        const QString name = toolbarLabel(reg, tabs[i]) + QStringLiteral(" tab");
        queue.push_back({WherePlace::Root::Tab, i, tabs[i], {}, name, name});
    }
    for (int head = 0; head < queue.size(); ++head) {
        const Way way = queue[head];
        if (seen.contains(way.toolbar)) continue;
        seen.insert(way.toolbar);
        const Toolbar* tb = reg.toolbar(way.toolbar);
        if (!tb) continue;
        for (int k = 0; k < tb->buttons.size(); ++k) {
            const ToolButtonDef& b = tb->buttons[k];
            for (const bool right : {false, true}) {
                if (!isCommand(reg, right ? b.right : b.left, commandId)) continue;
                WherePlace p;
                p.kind = WherePlace::Kind::Button;
                p.actionId = right ? b.right : b.left;
                p.root = way.root;
                p.rootIndex = way.rootIndex;
                p.steps = way.steps;
                p.steps.push_back({way.toolbar, k});
                p.right = right;
                p.text = QStringLiteral("Toolbar: ") + way.words + QStringLiteral(" > ") + buttonName(reg, b) +
                         (right ? QStringLiteral(" (right click)") : QStringLiteral(" (left click)"));
                p.brief = way.brief + QStringLiteral(" ▸ ") + buttonName(reg, b) + (right ? QStringLiteral(" (right)") : QString());
                out.push_back(p);
            }
            if (!b.flyout.isEmpty() && way.steps.size() + 1 < kMaxDepth && !seen.contains(b.flyout)) {
                Way next = way;
                next.toolbar = b.flyout;
                next.steps.push_back({way.toolbar, k});
                next.words += QStringLiteral(" > ") + buttonName(reg, b) + QStringLiteral(" ▸ ") + toolbarLabel(reg, b.flyout);
                next.brief += QStringLiteral(" ▸ ") + buttonName(reg, b);
                queue.push_back(next);
            }
        }
    }
    return out;
}

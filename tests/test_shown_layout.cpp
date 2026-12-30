// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32E (docs/commands/ai_native_features.md, 32E and row 14b): the interface leaves out the commands DNURBS does
// not make (status skip). The layout file keeps their places; the registry still knows them. With --counts, prints each
// toolbar's and menu's items before and after (the table in the card).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <algorithm>
#include <cstdio>

#include "Registry.h"
#include "WhereIs.h"

namespace {
int failed = 0, checks = 0;
void check(bool ok, const char* what, int line)
{
    ++checks;
    if (!ok) {
        ++failed;
        std::printf("  FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

const QStringList kSkipBars = {QStringLiteral("tb.render_tools"),  QStringLiteral("tb.lights"),
                               QStringLiteral("tb.light_tools"),   QStringLiteral("tb.texture_mapping"),
                               QStringLiteral("tb.animation_setup"), QStringLiteral("tb.animation_preview")};

// Skipped commands on buttons (left and right clicks) and menu items, in the given toolbars and menus.
int skippedSlots(const Registry& reg, bool full)
{
    int n = 0;
    // Every toolbar reachable from the tabs and the left toolbar, through the flyouts.
    QSet<QString> seen;
    QStringList queue = reg.fullLayout().toolbarTabs;
    for (const SidebarTab& s : reg.fullLayout().sidebarTabs) queue << s.toolbar;
    for (int i = 0; i < queue.size(); ++i) {
        if (seen.contains(queue[i])) continue;
        seen.insert(queue[i]);
        const Toolbar* tb = full ? reg.layoutToolbar(queue[i]) : reg.toolbar(queue[i]);
        if (!tb) continue;
        for (const ToolButtonDef& b : tb->buttons) {
            n += reg.isSkipped(b.left) + reg.isSkipped(b.right);
            if (!b.flyout.isEmpty()) queue << b.flyout;
        }
    }
    return n;
}

int countPlanned(const Registry& reg, const Toolbar& tb)
{
    int n = 0;
    for (const ToolButtonDef& b : tb.buttons)
        for (const QString& a : {b.left, b.right})
            n += !a.isEmpty() && reg.commandForAction(a) && reg.actionStatus(a) == CommandStatus::Planned;
    return n;
}

int realItems(const Menu& m)
{
    return int(std::count_if(m.items.begin(), m.items.end(), [](const MenuItem& it) { return it.kind != MenuItem::Separator; }));
}

void printCounts(const Registry& reg, const QStringList& toolbarIds, const QStringList& menuIds)
{
    std::printf("| toolbar | buttons before | after |\n|---|---|---|\n");
    for (const QString& id : toolbarIds) {
        const Toolbar* full = reg.layoutToolbar(id);
        const Toolbar* shown = reg.toolbar(id);
        const int before = full ? int(full->buttons.size()) : 0, after = shown ? int(shown->buttons.size()) : 0;
        if (before != after) std::printf("| %s | %d | %s |\n", qPrintable(full->label), before, after ? qPrintable(QString::number(after)) : "gone");
    }
    std::printf("\n| menu | items before | after |\n|---|---|---|\n");
    for (const QString& id : menuIds) {
        const Menu* full = reg.layoutMenu(id);
        const Menu* shown = reg.menu(id);
        const int before = full ? realItems(*full) : 0, after = shown ? realItems(*shown) : 0;
        if (before != after) std::printf("| %s (%s) | %d | %s |\n", qPrintable(full->label), qPrintable(id), before, after ? qPrintable(QString::number(after)) : "gone");
    }
}

// The registry with one command's status changed, in a scratch copy.
bool loadWithStatus(Registry& reg, QTemporaryDir& dir, const QString& commandId, const QString& status)
{
    const QString src = QStringLiteral(DNURBS_SOURCE_DIR "/registry");
    QDir().mkpath(dir.path() + QStringLiteral("/layouts"));
    for (const char* f : {"actions.json", "layouts/default.json"})
        if (!QFile::copy(src + u'/' + QLatin1String(f), dir.path() + u'/' + QLatin1String(f))) return false;
    QFile in(src + QStringLiteral("/commands.json"));
    if (!in.open(QIODevice::ReadOnly)) return false;
    QJsonObject root = QJsonDocument::fromJson(in.readAll()).object();
    QJsonArray commands = root["commands"].toArray();
    for (int i = 0; i < commands.size(); ++i) {
        QJsonObject c = commands[i].toObject();
        if (c["id"].toString() == commandId) c["status"] = status, commands[i] = c;
    }
    root["commands"] = commands;
    QFile out(dir.path() + QStringLiteral("/commands.json"));
    if (!out.open(QIODevice::WriteOnly)) return false;
    out.write(QJsonDocument(root).toJson());
    out.close();
    QString error;
    return reg.load(dir.path(), &error);
}
}  // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    Registry reg;
    QString error;
    if (!reg.load(QStringLiteral(DNURBS_SOURCE_DIR "/registry"), &error)) {
        std::printf("cannot load the registry: %s\n", qPrintable(error));
        return 1;
    }
    // Every toolbar and menu id of the layout file (the tabs, the left toolbar, flyouts, submenus).
    QStringList toolbarIds, menuIds;
    {
        QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/registry/layouts/default.json"));
        if (!f.open(QIODevice::ReadOnly)) return 1;
        const QJsonObject L = QJsonDocument::fromJson(f.readAll()).object();
        for (const auto& v : L["toolbars"].toArray()) toolbarIds << v.toObject()["id"].toString();
        for (const auto& v : L["menus"].toArray()) menuIds << v.toObject()["id"].toString();
    }
    if (app.arguments().contains(QStringLiteral("--counts"))) {
        printCounts(reg, toolbarIds, menuIds);
        return 0;
    }

    // 1: the layout file still holds the skipped places (98 on buttons, 33 menu items); the interface none. (Card B-A,
    // docs/commands/buttons_finish.md: Properties' Material page skipped, 97 before.)
    CHECK(skippedSlots(reg, true) == 98);
    CHECK(skippedSlots(reg, false) == 0);
    int fullItems = 0, shownItems = 0;
    for (const QString& id : menuIds) {
        if (const Menu* m = reg.layoutMenu(id))
            for (const MenuItem& it : m->items) fullItems += it.kind == MenuItem::CommandItem && reg.isSkipped(it.target);
        if (const Menu* m = reg.menu(id))
            for (const MenuItem& it : m->items) shownItems += it.kind == MenuItem::CommandItem && reg.isSkipped(it.target);
    }
    CHECK(fullItems == 33);
    CHECK(shownItems == 0);

    // 2: what is shown is whole: no skipped button, flyouts and submenus lead somewhere shown, gaps and separators tidy.
    for (const QString& id : toolbarIds) {
        const Toolbar* tb = reg.toolbar(id);
        if (!tb) continue;
        for (int k = 0; k < tb->buttons.size(); ++k) {
            const ToolButtonDef& b = tb->buttons[k];
            CHECK(!reg.isSkipped(b.left) && !reg.isSkipped(b.right));
            CHECK(b.flyout.isEmpty() || reg.toolbar(b.flyout) || !reg.layoutToolbar(b.flyout));
            if (k == 0) CHECK(!b.separatorBefore);
        }
        CHECK(!tb->buttons.isEmpty() || reg.layoutToolbar(id)->buttons.isEmpty());
        // Planned (made later) buttons stay, greyed.
        CHECK(countPlanned(reg, *tb) == countPlanned(reg, *reg.layoutToolbar(id)));
    }
    for (const QString& id : menuIds) {
        const Menu* m = reg.menu(id);
        if (!m) continue;
        for (int k = 0; k < m->items.size(); ++k) {
            const MenuItem& it = m->items[k];
            if (it.kind == MenuItem::Separator) {
                CHECK(k > 0 && k + 1 < m->items.size());
                CHECK(k == 0 || m->items[k - 1].kind != MenuItem::Separator);
            }
            if (it.kind == MenuItem::Submenu) CHECK(reg.menu(it.target) || !reg.layoutMenu(it.target));
        }
    }

    // 3: the six toolbars made only of skipped buttons: not shown, not on the tabs, kept in the layout file.
    for (const QString& id : kSkipBars) {
        CHECK(reg.toolbar(id) == nullptr);
        CHECK(reg.layoutToolbar(id) != nullptr);
        CHECK(!reg.layout().toolbarTabs.contains(id));
    }
    CHECK(reg.fullLayout().toolbarTabs.contains(QStringLiteral("tb.render_tools")));
    CHECK(reg.layout().toolbarTabs.size() == reg.fullLayout().toolbarTabs.size() - 1);  // Render Tools was the one tab
    CHECK(reg.layout().sidebarTabs.size() == reg.fullLayout().sidebarTabs.size());
    // Standard: Render (with the Render Tools flyout) and Spotlight (Lights) gone; their neighbours kept.
    const Toolbar* standard = reg.toolbar(QStringLiteral("tb.standard"));
    CHECK(standard && standard->buttons.size() == reg.layoutToolbar(QStringLiteral("tb.standard"))->buttons.size() - 2);
    for (const ToolButtonDef& b : standard ? standard->buttons : QVector<ToolButtonDef>{})
        CHECK(!kSkipBars.contains(b.flyout));

    // 4: the Render menu keeps Render Window and Presentation Board (our own, cards THREE-RENDER, SHOW-BOARD), a separator and Show Safe Frame only (its panels and renderer submenus gone); View has no Raytraced.
    const Menu* render = reg.menu(QStringLiteral("menu.render"));
    CHECK(render && render->items.size() == 4 && render->items[0].target == u"render.render_window" &&
          render->items[1].target == u"render.presentation_board" && render->items[2].kind == MenuItem::Separator && render->items[3].target == u"render.show_safe_frame");
    CHECK(reg.menu(QStringLiteral("menu.render_panels")) == nullptr);
    CHECK(reg.menu(QStringLiteral("menu.render_current_renderer")) == nullptr);
    CHECK(reg.layout().menubar.contains(QStringLiteral("menu.render")));
    CHECK(reg.layout().menubar.size() == reg.fullLayout().menubar.size());
    if (const Menu* view = reg.menu(QStringLiteral("menu.view")))
        for (const MenuItem& it : view->items) CHECK(it.label != u"Raytraced");
    // Window > Panels: the material, light and render panels gone, the others kept.
    const Menu* panels = reg.menu(QStringLiteral("menu.window_panels"));
    CHECK(panels && realItems(*panels) == realItems(*reg.layoutMenu(QStringLiteral("menu.window_panels"))) - 7);

    // 5: the registry still knows them (find_commands, the structure export, typing the name).
    const Command* rc = reg.commandByName(QStringLiteral("Render"));
    CHECK(rc && rc->status == CommandStatus::Skip);
    CHECK(reg.countWithStatus(CommandStatus::Skip) == 79);
    CHECK(reg.commandNames().contains(QStringLiteral("Render")));
    CHECK(!reg.commandMenuPath(QStringLiteral("render.render")).isEmpty());  // where it would be
    CHECK(reg.commandLabel(QStringLiteral("render.render")) == u"Render");
    // WhereIs finds no button or menu item for it (nothing hidden to point at); a made command as before.
    CHECK(wherePlaces(reg, QStringLiteral("render.render")).isEmpty());
    CHECK(!wherePlaces(reg, QStringLiteral("render.show_safe_frame")).isEmpty());
    CHECK(!wherePlaces(reg, reg.commandByName(QStringLiteral("Line"))->id).isEmpty());

    // 6: a command changed from skip shows again in its old place: Render, before the same neighbour as in the file.
    {
        QTemporaryDir dir;
        Registry back;
        CHECK(dir.isValid() && loadWithStatus(back, dir, QStringLiteral("render.render"), QStringLiteral("planned")));
        const Toolbar* fullStd = back.layoutToolbar(QStringLiteral("tb.standard"));
        const Toolbar* std2 = back.toolbar(QStringLiteral("tb.standard"));
        int at = -1, fullAt = -1;
        for (int k = 0; std2 && k < std2->buttons.size(); ++k)
            if (std2->buttons[k].left == u"render.render") at = k;
        for (int k = 0; fullStd && k < fullStd->buttons.size(); ++k)
            if (fullStd->buttons[k].left == u"render.render") fullAt = k;
        CHECK(at > 0 && fullAt > 0);
        if (at > 0 && fullAt > 0) CHECK(std2->buttons[at - 1].left == fullStd->buttons[fullAt - 1].left);
        // Its flyout, Render Tools, comes back holding Render alone (the rest is skipped still).
        const Toolbar* tools = back.toolbar(QStringLiteral("tb.render_tools"));
        CHECK(tools && tools->buttons.size() == 1 && tools->buttons[0].left == u"render.render");
        if (at > 0) CHECK(std2->buttons[at].flyout == u"tb.render_tools");
        CHECK(back.layout().toolbarTabs.contains(QStringLiteral("tb.render_tools")));
        const Menu* r = back.menu(QStringLiteral("menu.render"));
        CHECK(r && r->items.size() > 3 && r->items[0].target == u"render.render_window" && r->items[3].target == u"render.render");
        CHECK(!wherePlaces(back, QStringLiteral("render.render")).isEmpty());
    }

    std::printf("%s shown_layout (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}

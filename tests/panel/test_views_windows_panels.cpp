// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md, section 5 rows 7-11): the panels Commands, CommandHelp,
// Macros, MacroEditor, FileExplorer, BoxEdit and MeshRepair, driven through their hooks. Called from the panel tests'
// main (tests/test_layers_panel.cpp).
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <cstdio>

#include "ViewsWindowsPanels.h"
#include "core/Document.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_views_windows_panels.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void viewsWindowsPanelsChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;

    // ---- Row 7: Commands, searched by name, Chinese name or id; a row runs.
    {
        QString ran;
        CommandsPanel p({{"BackgroundBitmap", "view.background_bitmap", QStringLiteral("背景图"), "done", true},
                         {"Picture", "surface.picture", QStringLiteral("图片"), "done", true},
                         {"Line", "curve.line", QStringLiteral("直线"), "done", true},
                         {"Gem", "tools.gem", QString(), "planned", false}},
                        [&ran](const QString& n) { ran = n; });
        CHECK(p.shownCount() == 4);
        p.setFilter(QStringLiteral("bitmap"));
        CHECK(p.shownCount() == 1 && p.shownName(0) == QStringLiteral("BackgroundBitmap"));
        p.setFilter(QStringLiteral("图片"));
        CHECK(p.shownCount() == 1 && p.shownName(0) == QStringLiteral("Picture"));
        p.setFilter(QStringLiteral("curve."));
        CHECK(p.shownCount() == 1);
        p.runRow(0);
        CHECK(ran == QStringLiteral("Line"));
        p.search()->setText(QString());
        CHECK(p.shownCount() == 4);
    }

    // ---- Row 8: CommandHelp shows a command's card, follows the running command unless pinned, lists the cards.
    {
        std::vector<dn::HelpCard> cards{dn::helpCardOf("folded_shell.md", "# 功能卡：折板壳\n> 命令：`FoldedShell`\n"),
                                        dn::helpCardOf("views_windows.md", "# 功能卡：视图\n> 命令：`Picture`、`Help`\n")};
        int reads = 0;
        CommandHelpPanel p(cards, [&reads](const QString& f) {
            ++reads;
            return QStringLiteral("# %1\n\ntext").arg(f);
        });
        CHECK(p.currentFile().isEmpty() && p.listedCount() == 2);
        CHECK(p.showCommand(QStringLiteral("foldedshell")) && p.currentFile() == QStringLiteral("folded_shell.md"));
        p.follow(QStringLiteral("Picture"));
        CHECK(p.currentFile() == QStringLiteral("views_windows.md"));
        p.findChild<QCheckBox*>()->setChecked(true);  // pinned
        p.follow(QStringLiteral("FoldedShell"));
        CHECK(p.currentFile() == QStringLiteral("views_windows.md") && p.pinned());
        CHECK(!p.showCommand(QStringLiteral("NoSuch")) && p.currentFile().isEmpty());
        p.showIndex(QStringLiteral("折板"));
        CHECK(p.listedCount() == 1);
        CHECK(reads == 2);
    }

    // ---- Row 11: Macros saved, replaced by name, run, removed; the editor runs its text and keeps it.
    {
        std::vector<std::pair<QString, QString>> runs;
        std::vector<Macro> stored;
        MacrosPanel p([&runs](const QString& text, const QString& name) { runs.push_back({text, name}); },
                      [&stored](const std::vector<Macro>& list) { stored = list; });
        p.save(QStringLiteral("两个圆"), QStringLiteral("Circle 0,0,0 5\nCircle 20,0,0 5"));
        CHECK(stored.size() == 1 && stored[0].name == QStringLiteral("两个圆"));
        p.save(QString(), QStringLiteral("Line 0,0,0 10,0,0"));  // unnamed: numbered
        CHECK(stored.size() == 2 && stored[1].name == QStringLiteral("Macro 01"));
        p.save(QStringLiteral("两个圆"), QStringLiteral("Circle 0,0,0 6"));  // same name: replaced
        CHECK(stored.size() == 2 && stored[0].text == QStringLiteral("Circle 0,0,0 6"));
        CHECK(p.run(QStringLiteral("两个圆")) && runs.size() == 1 && runs[0].first == QStringLiteral("Circle 0,0,0 6"));
        CHECK(!p.run(QStringLiteral("nope")));
        CHECK(p.remove(QStringLiteral("Macro 01")) && stored.size() == 1);
        MacrosPanel again([](const QString&, const QString&) {}, {});
        again.setMacros(stored);
        CHECK(again.macros().size() == 1);

        QString ranText, keptText;
        MacroEditorPanel e([&ranText](const QString& t) { ranText = t; }, [&keptText](const QString&, const QString& t) { keptText = t; });
        e.editor()->setPlainText(QStringLiteral("Box 0,0,0 10,10,0 5"));
        e.runText();
        CHECK(ranText == QStringLiteral("Box 0,0,0 10,10,0 5"));
    }

    // ---- FileExplorer: a folder shown; a file activated goes to the window, a folder opens.
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkdir(QStringLiteral("sub"));
        QFile f(dir.path() + QStringLiteral("/a.3dm"));
        f.open(QIODevice::WriteOnly);
        f.close();
        QString opened;
        FileExplorerPanel p([&opened](const QString& path) { opened = path; });
        p.setFolder(dir.path());
        CHECK(QDir(p.folder()) == QDir(dir.path()));
        p.activate(dir.path() + QStringLiteral("/a.3dm"));
        CHECK(QFileInfo(opened).fileName() == QStringLiteral("a.3dm"));
        p.activate(dir.path() + QStringLiteral("/sub"));
        CHECK(QFileInfo(p.folder()).fileName() == QStringLiteral("sub"));
        p.up();
        CHECK(QDir(p.folder()) == QDir(dir.path()));
    }

    // ---- Row 9: BoxEdit: the box's values, a size typed (uniform or not), Apply gives centre and size.
    {
        std::optional<ON_BoundingBox> box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 4));
        ON_3dPoint gotCentre = ON_3dPoint::UnsetPoint;
        ON_3dVector gotSize = ON_3dVector::UnsetVector;
        BoxEditPanel p([&box] { return box; },
                       [&](const ON_3dPoint& c, const ON_3dVector& s) {
                           gotCentre = c, gotSize = s;
                           box = ON_BoundingBox(c - 0.5 * s, c + 0.5 * s);
                       });
        CHECK(p.hasBox() && p.value(0) == 5 && p.value(3) == 10 && p.value(5) == 4);
        p.setValue(3, 20);
        CHECK(p.value(3) == 20 && p.value(4) == 10);
        p.applyNow();
        CHECK(gotSize.x == 20 && gotSize.y == 10 && gotCentre.x == 5);
        CHECK(p.value(3) == 20);  // read again from the changed box
        p.setUniform(true);
        p.setValue(3, 40);
        CHECK(p.value(4) == 20 && p.value(5) == 8);
        box.reset();
        p.refresh();
        CHECK(!p.hasBox());
        gotSize = ON_3dVector::UnsetVector;
        p.applyNow();
        CHECK(gotSize == ON_3dVector::UnsetVector);  // nothing selected: nothing applied
    }

    // ---- Row 10: MeshRepair: the selected mesh's problems with the commands that mend them; a fix runs one.
    {
        ON_Mesh open;
        open.SetVertex(0, ON_3dPoint(0, 0, 0));
        open.SetVertex(1, ON_3dPoint(1, 0, 0));
        open.SetVertex(2, ON_3dPoint(1, 1, 0));
        open.SetVertex(3, ON_3dPoint(0, 1, 0));
        open.SetQuad(0, 0, 1, 2, 3);
        bool selected = true;
        std::vector<std::pair<QString, QString>> ran;
        MeshRepairPanel p(
            [&]() -> std::optional<std::pair<QString, dn::MeshRepairReport>> {
                if (!selected) return std::nullopt;
                return std::make_pair(QStringLiteral("scan"), dn::meshRepairReport(open));
            },
            [&ran](const QString& c, const QString& a) { ran.push_back({c, a}); });
        CHECK(p.fixes().contains(QStringLiteral("FillMeshHoles")));
        const int row = int(p.fixes().indexOf(QStringLiteral("FillMeshHoles")));
        CHECK(p.fix(row) && ran.size() == 1 && ran[0].first == QStringLiteral("FillMeshHoles"));
        selected = false;
        p.recheck();
        CHECK(p.problems().isEmpty() && !p.fix(0));
    }
}

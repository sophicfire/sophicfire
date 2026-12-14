// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71D (docs/commands/batch71_blender_unreal.md, "71D 操作即命令"): the CommandHistory window's "All actions" page,
// fed by the recorder (core/ActionLog.h) as the window wires it, with edits made through the real Layers and Properties
// panels; the lines picked there run again on a fresh document and give the same model. Called from the panel tests'
// main (tests/test_layers_panel.cpp).
#include <QListWidget>
#include <QTabWidget>
#include <cstdio>

#include "CommandHistoryWindow.h"
#include "LayersPanel.h"
#include "PropertiesPanel.h"
#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_history_actions_71d.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void historyActionsChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::ActionRecorder rec(doc);
    CommandHistoryWindow w;
    rec.setOnLine([&](const dn::ActionLine& l) { w.appendAction({QString::fromStdString(l.macroLine()), l.byAi}); });
    run.setActionTap({[&](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                          rec.commandStarted(n, a, h);
                      },
                      [&](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                      [&](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    // The window's look after each change (MainWindow::actionsDocChanged, here straight after each panel edit).
    PropertiesPanel props(doc, [](const QString&) {});
    LayersPanel layers(doc, [](const QString&) {});

    CHECK(w.tabs() && w.tabs()->count() == 2 && w.tabs()->tabText(1).contains(QStringLiteral("actions"), Qt::CaseInsensitive));
    run.typed("Box");
    run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
    run.input(dn::Input::picked(ON_3dPoint(10, 20, 0)));
    run.typed("5");
    CHECK(doc.objects().size() == 1 && w.actionsList()->count() == 1);
    doc.select(doc.objects()[0].id);
    props.refresh();
    props.setName(QStringLiteral("Wall A"));
    rec.flush();
    props.setColor(ON_Color(255, 0, 0));
    rec.flush();
    layers.newLayer();  // the Layers panel's New: a layer made current
    rec.flush();
    layers.clicked(1, LayersPanel::On);  // another layer's On column: off
    rec.flush();
    QStringList all;
    for (int i = 0; i < w.actionsList()->count(); ++i) all << w.actionsList()->item(i)->text();
    CHECK(all.join(u'\n').contains(QStringLiteral("SetObjectName \"Wall A\"")));
    CHECK(all.join(u'\n').contains(QStringLiteral("SetObjectColor #ff0000")));
    CHECK(all.join(u'\n').contains(QStringLiteral("-Layer New")));
    CHECK(all.join(u'\n').contains(QStringLiteral("-Layer Current")));
    // A note is grey and stays a comment.
    rec.note("a stroke by hand", "edit");
    QListWidgetItem* last = w.actionsList()->item(w.actionsList()->count() - 1);
    CHECK(last->text() == QStringLiteral("# note: a stroke by hand") && last->font().italic());
    // Nothing picked: every line is given; some picked: those.
    CHECK(w.selectedActionLines().size() == w.actionsList()->count());
    w.actionsList()->item(0)->setSelected(true);
    CHECK(w.selectedActionLines() == QStringList{QStringLiteral("Box 0,0,0 10,20,0 5")});
    w.actionsList()->clearSelection();
    // The lines saved as a macro (as Save as Macro writes them) run on a fresh document and give the same model.
    std::vector<dn::ActionLine> lines;
    for (const QString& l : w.selectedActionLines()) {
        dn::ActionLine a;
        a.note = l.startsWith(QStringLiteral("# note: "));
        a.text = (a.note ? l.mid(8) : l).toStdString();
        lines.push_back(a);
    }
    dn::Document fresh;
    dn::CommandRunner r2(fresh);
    dn::CommandFilePlayer player(r2);
    r2.onFinished([&](const std::string&) { player.commandEnded(true); });
    r2.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.play(dn::commandFileLines(dn::actionsMacroText(lines)), "actions.txt");
    CHECK(!player.playing() && player.stoppedAt() == -1);
    CHECK(fresh.objects().size() == 1 && fresh.objects()[0].name == "Wall A" && fresh.objects()[0].color == ON_Color(255, 0, 0));
    CHECK(fresh.layers().size() == doc.layers().size() && fresh.currentLayer() == doc.currentLayer());
    CHECK(!doc.layers()[1].visible && !fresh.layers()[1].visible);
    CHECK(fresh.layers().back().name == doc.layers().back().name);
    // The page shown in front.
    w.showActions();
    CHECK(w.tabs()->currentIndex() == 1);
}

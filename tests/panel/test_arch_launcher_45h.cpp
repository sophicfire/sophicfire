// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): the Architecture window. It opens with a card
// for each of batch 45's tools, each with its built-in thumbnail; a node card names a built-in example and clicking it
// hands that card over; every node card's example loads into the node editor and computes with no node in error; a
// command card hands over its command's action. Called from the panel tests' main (tests/test_layers_panel.cpp);
// DNURBS_PANEL_45H=1 runs only these.
#include <QAbstractButton>
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QPixmap>
#include <QPointer>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <set>

#include "ArchitectureLauncher.h"
#include "McpNodesExplain.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_arch_launcher_45h.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

bool settle(NodeEditorWindow& ed, int ms)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 300) && t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 10);
    QApplication::processEvents();
    return !ed.computing();
}
}  // namespace

void archLauncherChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;

    // The cards: unique keys, both languages, a known example or a command, a thumbnail each.
    CHECK(archCards().size() == 18);  // 50E: one window type on three hosts; card 49F: the Style card; card 61D: the Form language card
    std::set<QString> keys;
    int commands = 0;
    for (const ArchCard& c : archCards()) {
        keys.insert(c.key);
        CHECK(!c.title.isEmpty() && !c.titleZh.isEmpty() && !c.line.isEmpty() && !c.lineZh.isEmpty() && !c.batch.isEmpty());
        CHECK(!archSectionTitle(c.section).isEmpty() && archSectionTitle(c.section) != c.section);
        if (c.command) {
            ++commands;
            CHECK(!c.commandName.isEmpty() && c.target.contains(u'.'));
        } else {
            CHECK(findNodeExample(c.target) != nullptr);
        }
        const QPixmap thumb(QStringLiteral(":/arch_launcher/%1.png").arg(c.key));
        CHECK(!thumb.isNull() && thumb.width() >= 200 && thumb.width() <= 640);
        if (thumb.isNull()) std::printf("  no thumbnail for %s\n", qPrintable(c.key));
    }
    CHECK(keys.size() == archCards().size());
    CHECK(commands == 5);  // card 49F: ArchStyleSheet; card 61D: FormStyle
    CHECK(findArchCard(QStringLiteral("ROOFS")) && !findArchCard(QStringLiteral("nope")));
    CHECK(archCardsJson().size() == int(archCards().size()));

    // The window: a card button for each, in order; a click hands the card over.
    QWidget parent;
    std::vector<QString> opened;
    auto* w = new ArchitectureLauncher(&parent, [&](const ArchCard& c) { opened.push_back(c.key); });
    QPointer<ArchitectureLauncher> guard(w);
    w->show();
    QApplication::processEvents();
    CHECK(w->objectName() == u"archLauncher" && !w->windowTitle().isEmpty());
    int buttons = 0;
    for (const ArchCard& c : archCards()) {
        auto* b = w->findChild<QAbstractButton*>(QStringLiteral("archCard_") + c.key);
        CHECK(b != nullptr);
        if (b) {
            ++buttons;
            CHECK(b->isVisible() && b->width() > 200 && b->height() > 200);
        }
    }
    CHECK(buttons == int(archCards().size()));
    CHECK(w->findChild<QLabel*>(QStringLiteral("archSection_buildings")) && w->findChild<QLabel*>(QStringLiteral("archSection_landscape")));
    if (auto* b = w->findChild<QAbstractButton*>(QStringLiteral("archCard_roofs"))) b->click();
    if (auto* b = w->findChild<QAbstractButton*>(QStringLiteral("archCard_import_map"))) b->click();
    CHECK(opened.size() == 2 && opened[0] == u"roofs" && opened[1] == u"import_map");
    CHECK(guard && guard->isVisible());  // it stays open for the next card
    // The grid stays four across: the fourth card of a section sits right of the third.
    auto* b3 = w->findChild<QAbstractButton*>(QStringLiteral("archCard_office"));
    auto* b4 = w->findChild<QAbstractButton*>(QStringLiteral("archCard_perimeter_block"));
    CHECK(b3 && b4 && b4->x() > b3->x() && b4->y() == b3->y());
    if (guard) guard->close();
    QApplication::processEvents();

    // Every node card's example in the editor: loads, computes, no node in error (the roofs example reads the sun: the
    // Environment pack from the build, as in the app).
    namespace fs = std::filesystem;
    const fs::path user = fs::temp_directory_path() / ("sf45h_panel_" + std::to_string(::getpid()));
    fs::create_directories(user);
    dn::nodes::setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    dn::nodes::loadNodePacks(user.string(), {});
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    for (const ArchCard& c : archCards()) {
        if (c.command) continue;
        const NodeExample* ex = findNodeExample(c.target);
        if (!ex) continue;
        QElapsedTimer t;
        t.start();
        QString error;
        const bool loaded = ed->loadFrom(ex->file, &error);
        CHECK(loaded);
        const bool done = settle(*ed, 60000);
        CHECK(done);
        int errors = 0;
        for (const Node& n : ed->graph().nodes()) {
            if (const NodeState* s = ed->graph().state(n.id); s && !s->error.empty()) {
                ++errors;
                std::printf("  %s: node %s: %s\n", qPrintable(c.key), n.kind.c_str(), s->error.c_str());
            }
        }
        CHECK(loaded && !ed->graph().nodes().empty() && errors == 0);
        std::printf("  %-18s %-28s %3d nodes, %5lld ms\n", qPrintable(c.key), qPrintable(c.target), int(ed->graph().nodes().size()), (long long)t.elapsed());
    }
    std::error_code ec;
    fs::remove_all(user, ec);
}

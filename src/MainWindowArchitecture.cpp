// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): the ArchitectureTools command.
//   ArchitectureTools               the Architecture window (also the icon in the tool row under the viewports)
//   ArchitectureTools List          the cards' keys, what each opens (for the command line and MCP)
//   ArchitectureTools Open=<key>    one card, as clicking it does (ArchitectureTools <key> too)
// A node card puts its example graph in the node editor, the Node Examples window's way; a command card runs its action,
// as its toolbar button does.
#include <QTimer>

#include "ArchitectureLauncher.h"
#include "ControlServer.h"
#include "Language.h"
#include "MainWindow.h"
#include "McpNodesExplain.h"
#include "NodeEditor.h"

bool MainWindow::runArchitectureToolsCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("ArchitectureTools"), Qt::CaseInsensitive) != 0) return false;
    if (words.size() == 1) {
        showArchitectureLauncher();
        return true;
    }
    QString key = words[1];
    if (key.compare(QStringLiteral("List"), Qt::CaseInsensitive) == 0 || key.compare(QStringLiteral("List=Yes"), Qt::CaseInsensitive) == 0) {
        say(qtr("ArchitectureTools: %1 cards; ArchitectureTools Open=<key> opens one:", int(archCards().size())));
        const bool zh = dn::currentLanguage() == u"zh_CN";
        for (const ArchCard& c : archCards())
            say(QStringLiteral("  %1  %2 (%3 %4)")
                    .arg(c.key, zh ? c.titleZh : c.title, c.command ? qtr("command") : qtr("node example"), c.command ? c.commandName : c.target));
        return true;
    }
    if (key.section(u'=', 0, 0).compare(QStringLiteral("Open"), Qt::CaseInsensitive) == 0) key = key.section(u'=', 1);
    const ArchCard* c = findArchCard(key);
    if (!c) {
        QStringList keys;
        for (const ArchCard& x : archCards()) keys << x.key;
        say(qtr("ArchitectureTools: no card \"%1\" (cards: %2).", key, keys.join(QStringLiteral(", "))));
        return true;
    }
    openArchCard(*c);
    return true;
}

void MainWindow::showArchitectureLauncher()
{
    if (!m_archLauncher) m_archLauncher = new ArchitectureLauncher(this, [this](const ArchCard& c) { openArchCard(c); });
    m_archLauncher->show();
    m_archLauncher->raise();
    m_archLauncher->activateWindow();
    say(qtr("ArchitectureTools: %1 tools. Click a card: a node graph opens in the node editor, a command starts.", int(archCards().size())));
}

void MainWindow::openArchCard(const ArchCard& card)
{
    const bool forClient = m_control && m_control->answering();
    if (card.command) {
        // ImportOSM opens a file window: an MCP client gives the path itself, where the file permission is checked.
        if (forClient && m_controlViaMcp && isFileCommand(card.commandName)) {
            say(qtr("ArchitectureTools: %1 reads a file: run_command %1 with the file's whole path (it needs Full permission).", card.commandName));
            return;
        }
        runAction(card.target);
        return;
    }
    const NodeExample* ex = findNodeExample(card.target);
    if (!ex) {
        say(qtr("ArchitectureTools: the example %1 is missing.", card.target));
        return;
    }
    NodeEditorWindow* ed = nodeEditor(true);
    QString error;
    if (!ed->loadFrom(ex->file, &error)) {
        say(qtr("ArchitectureTools: %1 could not be opened: %2", card.title, error));
        return;
    }
    const bool zh = dn::currentLanguage() == u"zh_CN";
    say(qtr("ArchitectureTools: %1 opened in the node editor; its comment frames say what it shows, its sliders and handles change it.",
            zh ? card.titleZh : card.title));
    if (!forClient) {
        ed->show();
        ed->raise();
        ed->activateWindow();
        return;
    }
    // Shown after the answer (a window shown while a request is answered answers it as "opened"), as nodes op=example.
    auto* later = new QTimer(this);
    later->setInterval(50);
    connect(later, &QTimer::timeout, this, [this, later, ed, n = 0]() mutable {
        if (m_control && m_control->answering() && ++n < 200) return;
        later->stop();
        later->deleteLater();
        if (m_nodeEditor == ed) {
            ed->show();
            ed->raise();
        }
    });
    later->start();
}

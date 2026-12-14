// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): batch 45's tools in one place. The
// Architecture icon in the tool row under the viewports (and the ArchitectureTools command) opens a window of cards, one
// per tool: a thumbnail, a title in both languages and one sentence. A node card opens its example graph in the node
// editor (as the Node Examples window does); a command card starts its command (ImportOSM, ExplodedAssembly,
// ScatterBrush). The thumbnails are small PNGs drawn from the examples (data/arch_launcher/, built in as
// :/arch_launcher/<key>.png; tools/arch_launcher/make_thumbnails.py draws them again).

#include <QDialog>
#include <QJsonArray>
#include <QString>
#include <functional>
#include <vector>

struct ArchCard {
    QString key;       // "roofs"
    QString section;   // "buildings", "sites", "structures", "landscape"
    bool command = false;
    QString target;    // a node example's key, or a command's action id (command cards)
    QString commandName;  // command cards: the command's name ("ImportOSM")
    QString title, titleZh;
    QString line, lineZh;  // one sentence
    QString batch;     // "45A" ...
};

const std::vector<ArchCard>& archCards();
const ArchCard* findArchCard(const QString& key);  // case does not matter
QJsonArray archCardsJson();                        // for MCP: key, kind, title, what, opens
QString archSectionTitle(const QString& section);  // the current language's

class ArchitectureLauncher : public QDialog {
    Q_OBJECT
public:
    // `open` is called with the card clicked (the window stays open).
    ArchitectureLauncher(QWidget* parent, std::function<void(const ArchCard&)> open);

private:
    std::function<void(const ArchCard&)> m_open;
};

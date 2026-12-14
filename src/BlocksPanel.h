// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Blocks panel (docs/commands/blocks.md, BlockManager): the model's block definitions with a small picture, how many
// instances each has, and buttons to insert, select the instances of, edit, rename and delete one.

#include <QWidget>

#include <functional>

#include "core/Document.h"

class QTreeWidget;
class QPushButton;

class BlocksPanel : public QWidget {
public:
    struct Hooks {
        std::function<void(const QString& command, const QString& args)> run;  // a command started on the command line
        std::function<void(const QString& line)> say;
        // Asks for a new name (rename), and whether to delete (with the instances' count); tests answer directly.
        std::function<QString(const QString& current)> askName;
        std::function<bool(const QString& name, int instances)> confirmDelete;
    };
    BlocksPanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    // The list made again from the document (cheap when nothing changed).
    void refresh();
    // The rows' texts ("Name", "4"): for tests.
    int rowCount() const;
    QString rowName(int row) const;
    QString rowCountText(int row) const;
    void selectRow(int row);
    // The buttons' work on the chosen row (also for tests).
    void insertChosen();
    void selectInstances();
    void editChosen();
    void renameChosen();
    void deleteChosen();
    // A small picture of a block: its pieces seen from the south-west, above, in their colours.
    static QPixmap thumbnail(const dn::Document& doc, const ON_UUID& block, int size);

private:
    const dn::BlockDefinition* chosen() const;
    dn::Document& m_doc;
    Hooks m_hooks;
    QTreeWidget* m_list = nullptr;
    unsigned m_shownVersion = 0;
    size_t m_shownObjects = size_t(-1);
};

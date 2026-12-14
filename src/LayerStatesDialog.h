// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// LayerStateManager's window (docs/commands/layer_tools.md, item 5): a small floating window listing the saved layer
// states, with Save, Restore, Rename and Delete. Restoring is one undo step; the states are kept in the 3dm file.

#include <functional>

#include <QDialog>

#include "core/Document.h"

class QListWidget;

class LayerStatesDialog : public QDialog {
public:
    // `say` puts a line in the command history.
    LayerStatesDialog(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent = nullptr);
    // Lists the document's states again (call after the model changes: another file opened).
    void refresh();
    QListWidget* list() const { return m_list; }
    // What the buttons do, with the name given (the buttons ask for it); false with the reason said.
    bool save(const QString& name);
    bool restore(const QString& name);
    bool rename(const QString& name, const QString& to);
    bool remove(const QString& name);

private:
    QString picked() const;
    dn::Document& m_doc;
    std::function<void(const QString&)> m_say;
    QListWidget* m_list = nullptr;
};

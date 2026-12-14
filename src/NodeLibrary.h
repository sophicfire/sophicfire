// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Nodes card, the node library (docs/commands/nodes.md, 修正 2026-11-18): the panel on the left of the NodeEditor that
// lists every kind of node, so a user who does not know the names yet can browse them. Groups that fold (Frequent,
// Params, Vector, List, Math, Model, then the commands by their menu: Curve, Surface ...); each row a coloured dot or
// the command's icon, its name in English and Chinese and one line on what it does; a filter box on top. Drag a row onto
// the canvas to put the node where it is let go; double-click it to put it in the middle of the view.

#include <QListWidget>
#include <QWidget>

class NodeEditorWindow;
class QLineEdit;

// The list itself: rows carry their node kind so a drag takes it along.
class NodeLibraryList : public QListWidget {
    Q_OBJECT
public:
    using QListWidget::QListWidget;
    static QString mimeType();  // "application/x-dnurbs-node-kind": the kind key as UTF-8

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override;
    QStringList mimeTypes() const override;
};

class NodeLibrary : public QWidget {
    Q_OBJECT
public:
    explicit NodeLibrary(NodeEditorWindow* editor);
    // A node of this kind was added (the Frequent group counts them).
    void noteUsed(const std::string& kind);
    void setFilter(const QString& text);
    // Lists the kinds again (batch 22: a node kind saved, a node pack turned on or off).
    void refresh() { rebuild(); }
    // The rows as shown (headers and nodes, hidden ones left out), for tests and the control channel.
    QStringList visibleRows() const;

private:
    void rebuild();
    void applyFilter();
    void toggle(QListWidgetItem* header);
    void saveOpenGroups() const;
    NodeEditorWindow* m_editor;
    QLineEdit* m_filter;
    NodeLibraryList* m_list;
    QStringList m_open;  // the groups shown open (by id: "frequent", "Params", "cmd:curve" ...)
};

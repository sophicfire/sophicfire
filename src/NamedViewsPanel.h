// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Named Views and Named CPlanes panels (docs/commands/named_views.md): the document's saved views (each with its
// small picture) or construction planes as a list. A double click restores one in the active viewport; its menu has
// Restore, Update (the active viewport's view or plane in its place), Rename and Delete; the buttons above save a new
// one (and, for CPlanes, import those of another file). Changes to the views are undo steps.

#include <functional>
#include <string>
#include <vector>

#include <QWidget>

#include "core/Document.h"

class QListWidget;
class QListWidgetItem;

class NamedViewsPanel : public QWidget {
public:
    enum class Kind { Views, CPlanes };
    // What the panel asks of the window: the active viewport's view (with its picture) or plane, and one put back on it;
    // Save and Import run as commands.
    struct Hooks {
        std::function<bool(const std::string& name, ON_3dmView& view, std::vector<unsigned char>& png)> currentView;
        std::function<void(const ON_3dmView& view)> restoreView;
        std::function<ON_Plane()> currentCPlane;
        std::function<void(const ON_Plane& plane)> restoreCPlane;
        std::function<void()> save;
        std::function<void()> import;
        std::function<void(const QString&)> say;
    };
    NamedViewsPanel(dn::Document& doc, Kind kind, Hooks hooks, QWidget* parent = nullptr);
    // Shows the list again if it changed (call after every change of the model).
    void refresh();
    QListWidget* list() const { return m_list; }
    Kind kind() const { return m_kind; }
    // What the double click and the menu do to the row `i` (also for tests and scripts).
    void restore(int i);
    void update(int i);
    bool rename(int i, const QString& name);
    void remove(int i);

private:
    int count() const;
    QString nameAt(int i) const;
    void rebuild();
    void edit(const char* what, const std::function<void()>& change);
    void menuAt(const QPoint& at);

    dn::Document& m_doc;
    Kind m_kind;
    Hooks m_hooks;
    QListWidget* m_list = nullptr;
    QStringList m_shown;               // the names shown (to rebuild only when they change)
    std::vector<size_t> m_shownImages;  // and the size of each picture (Views)
    bool m_building = false;
};

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): the Asset Library window's contents. A category tree on
// the left (all, then each kind with its categories), a grid of thumbnails on the right, a search box (Chinese, English,
// tags; every word must match) and which source to show (all, built in, mine, this document). An asset dragged out of
// the grid carries its key (mime type below): dropped on a viewport it is placed at the pointer, seated on the face
// below; dropped on the node editor's canvas a node group becomes a node. A double click shows its description below the
// grid. Right-click: Save Selection as Asset... (the model's selected objects), Refresh. The panel knows nothing of the
// window: it reads the library and draws thumbnails through hooks.

#include <QWidget>

#include <functional>
#include <map>

#include "core/Assets.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QTextBrowser;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

class AssetLibraryPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<dn::assets::Library()> load;                            // the three sources as they are now
        std::function<QString(const dn::assets::Asset&)> thumbnail;           // its PNG file (empty: none)
        std::function<void()> saveSelection;                                  // Save Selection as Asset...
        std::function<void(const QString& key)> placeOnSelection;             // the menu's Place (on the selected object)
        std::function<void(const QString& key, const QString& name, const QString& nameZh)> rename;  // card 77K: the user's own
        std::function<void(const QString& key)> remove;                       // card 77K: the user's own, out of the library
        std::function<void(const QString&)> say;
    };
    // What a dragged asset carries: its key ("builtin:bench"), UTF-8.
    static QString mimeType();
    explicit AssetLibraryPanel(Hooks hooks, QWidget* parent = nullptr);
    // Reads the library again and shows it (the tree, then the grid as filtered).
    void refresh();
    // Every thumbnail now (tests and pictures); the panel otherwise loads them a few at a time.
    void loadThumbnails();
    void setSearch(const QString& text);
    void setSource(const QString& source);  // "", "builtin", "user", "document"
    // Picks a tree row: "" all, "kind" or "kind/category".
    void setFilter(const QString& path);
    // The keys the grid shows, in order (tests).
    QStringList shownKeys() const;
    // Shows an asset's description below the grid (a double click does this).
    void showDescription(const QString& key);
    QString descriptionText() const;
    QLineEdit* searchBox() const { return m_search; }
    QTreeWidget* tree() const { return m_tree; }
    QListWidget* grid() const { return m_grid; }
    int thumbnailsShown() const;
    const dn::assets::Library& library() const { return m_lib; }

private:
    void fillTree();
    void fillGrid();
    void loadSomeThumbnails();
    void gridMenu(const QPoint& at);
    QString label(const dn::assets::Asset& a) const;

    Hooks m_h;
    dn::assets::Library m_lib;
    QLineEdit* m_search = nullptr;
    QComboBox* m_source = nullptr;
    QTreeWidget* m_tree = nullptr;
    QListWidget* m_grid = nullptr;
    QTextBrowser* m_about = nullptr;
    QLabel* m_count = nullptr;
    QTimer* m_thumbTimer = nullptr;
    QString m_filter;  // "", "kind", "kind/category"
    std::map<QString, QString> m_thumbFiles;  // key -> file (loaded)
};

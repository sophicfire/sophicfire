// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The right-hand panels of card panels_named (docs/commands/panels_named.md): Named Selections, Named Positions,
// Snapshots, Notes, Linetypes, Document Text and Notifications. The model's side of each is in core/NamedItems (tested
// there); these show it and ask the window, through hooks, for what only the window has (the views, display modes,
// names typed in a dialog).

#include <functional>
#include <string>
#include <vector>

#include <QDateTime>
#include <QStringList>
#include <QWidget>

#include "core/Document.h"

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QTableWidget;
class QTreeWidget;

// Named Selections, Named Positions or Snapshots: a list of names; a double click selects / restores one.
class NamedItemsPanel : public QWidget {
public:
    enum class Kind { Selections = 0, Positions = 1, Snapshots = 2 };
    struct Hooks {
        std::function<QString(const QString& title, const QString& suggested)> askName;  // empty: cancelled
        std::function<void(dn::Snapshot&)> captureWindow;   // a snapshot's views and display modes filled in
        std::function<void(const dn::Snapshot&)> applyWindow;  // and put back
        std::function<void(const QString&)> say;
        std::function<void()> changed;  // the model's saved items changed (the window marks the file modified)
    };
    NamedItemsPanel(dn::Document& doc, Kind kind, Hooks hooks, QWidget* parent = nullptr);
    void refresh();
    Kind kind() const { return m_kind; }
    QListWidget* list() const { return m_list; }
    // The snapshot parts asked for by the check boxes (Snapshots).
    dn::SnapshotParts parts() const;
    void setParts(const dn::SnapshotParts& p);

    // What the buttons and the menu do (also for tests and the control channel). save: under `name`, or asked for.
    bool save(const QString& name = {});
    bool restore(int i, bool add = false);  // Selections: select (add: to the selection); else put back
    bool update(int i);
    bool rename(int i, const QString& name);
    bool remove(int i);
    int indexOf(const QString& name) const;

private:
    int count() const;
    QString nameAt(int i) const;
    void rebuild();
    void menuAt(const QPoint& at);
    void say(const QString& s) const
    {
        if (m_hooks.say) m_hooks.say(s);
    }

    dn::Document& m_doc;
    Kind m_kind;
    Hooks m_hooks;
    QListWidget* m_list = nullptr;
    QCheckBox* m_part[5] = {};
    QStringList m_shown;
    bool m_building = false;
};

// Notes: the file's notes, edited in place; "Show when opening".
class NotesPanel : public QWidget {
public:
    NotesPanel(dn::Document& doc, std::function<void()> changed, QWidget* parent = nullptr);
    void refresh();  // the document's notes shown (after a file is opened)
    QPlainTextEdit* editor() const { return m_edit; }
    QCheckBox* showOnOpen() const { return m_show; }

private:
    dn::Document& m_doc;
    std::function<void()> m_changed;
    QPlainTextEdit* m_edit = nullptr;
    QCheckBox* m_show = nullptr;
    bool m_loading = false;
};

// Linetypes: the table with each one's look, pattern and uses; New, Rename, Pattern, Delete; the scale.
class LinetypesPanel : public QWidget {
public:
    struct Hooks {
        std::function<QString(const QString& title, const QString& label, const QString& text)> askText;  // empty: cancelled
        std::function<void(const QString&)> say;
        std::function<void()> changed;
    };
    LinetypesPanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    void refresh();
    QTreeWidget* tree() const { return m_tree; }
    QDoubleSpinBox* scale() const { return m_scale; }
    // name and pattern: asked for when empty.
    int create(const QString& name = {}, const QString& pattern = {});
    bool rename(int i, const QString& name = {});
    bool setPattern(int i, const QString& pattern = {});
    bool remove(int i);

private:
    void rebuild();
    dn::Document& m_doc;
    Hooks m_hooks;
    QTreeWidget* m_tree = nullptr;
    QDoubleSpinBox* m_scale = nullptr;
    QString m_shownKey;
    bool m_building = false;
};

// Document Text: the file's text fields (key = value), used as %<DocumentText("key")>% in text and annotations.
class DocumentTextPanel : public QWidget {
public:
    DocumentTextPanel(dn::Document& doc, std::function<void()> changed, QWidget* parent = nullptr);
    void refresh();
    QTableWidget* table() const { return m_table; }
    void addRow(const QString& key = {}, const QString& value = {});
    void removeRow(int row);

private:
    void store();  // the table into the document
    dn::Document& m_doc;
    std::function<void()> m_changed;
    QTableWidget* m_table = nullptr;
    bool m_building = false;
};

// Notifications: what DNURBS tells outside the command line (a file changed on disk, a file saved by a background
// step ...), newest first, with the time.
class NotificationsPanel : public QWidget {
public:
    explicit NotificationsPanel(QWidget* parent = nullptr);
    void add(const QString& text, const QDateTime& when = QDateTime::currentDateTime());
    void clear();
    int count() const;
    QString textAt(int i) const;  // 0: newest
    QListWidget* list() const { return m_list; }

private:
    QListWidget* m_list = nullptr;
    QLabel* m_empty = nullptr;
};

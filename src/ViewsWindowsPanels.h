// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 19, views_windows card (docs/commands/views_windows.md): the panels Commands, CommandHelp, Macros, MacroEditor,
// FileExplorer, BoxEdit and MeshRepair (also RepairTools). Each talks to the window through a few hooks only, so the
// panel tests (tests/panel/test_views_windows_panels.cpp) drive them without a window.

#include <functional>
#include <optional>
#include <vector>

#include <QWidget>

#include "core/ViewImages.h"

class QLineEdit;
class QTreeWidget;
class QListWidget;
class QPlainTextEdit;
class QTextBrowser;
class QLabel;
class QDoubleSpinBox;
class QCheckBox;
class QPushButton;
class QTreeView;
class QFileSystemModel;
class QVBoxLayout;

// Commands: every command with its Chinese name and state, a search line; a double click (or Enter) runs one.
class CommandsPanel : public QWidget {
public:
    struct Entry {
        QString name, id, label, status;  // label: the name shown in the interface's language
        bool runs = true;                 // done or partly done (others are listed greyed)
    };
    CommandsPanel(std::vector<Entry> entries, std::function<void(const QString& name)> run, QWidget* parent = nullptr);
    void setFilter(const QString& text);
    int shownCount() const;
    QString shownName(int row) const;  // the row-th shown one
    void runRow(int row);
    QLineEdit* search() const { return m_search; }

private:
    std::vector<Entry> m_entries;
    std::function<void(const QString&)> m_run;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_list = nullptr;
};

// CommandHelp / Help: our own card for a command, or the list of cards to choose from.
class CommandHelpPanel : public QWidget {
public:
    // `text`: a card's Markdown by its file name ("folded_shell.md").
    CommandHelpPanel(std::vector<dn::HelpCard> cards, std::function<QString(const QString& file)> text, QWidget* parent = nullptr);
    // Shows the command's card; false (the list shown, searched for it) when there is none.
    bool showCommand(const QString& nameOrId);
    void showIndex(const QString& filter = QString());
    void showCard(const QString& file);
    QString currentFile() const { return m_file; }  // empty while the list shows
    int listedCount() const;
    // Follows the running command (the window calls it as commands start): the card changes unless pinned.
    void follow(const QString& name);
    bool pinned() const;

private:
    std::vector<dn::HelpCard> m_cards;
    std::function<QString(const QString&)> m_text;
    QString m_file, m_followed;
    QLineEdit* m_search = nullptr;
    QListWidget* m_index = nullptr;
    QTextBrowser* m_view = nullptr;
    QLabel* m_title = nullptr;
    QCheckBox* m_pin = nullptr;
};

// Macros: a library of named macros (each its lines of commands); MacroEditor: one macro written and run.
struct Macro {
    QString name, text;
};
class MacrosPanel : public QWidget {
public:
    MacrosPanel(std::function<void(const QString& text, const QString& name)> run, std::function<void(const std::vector<Macro>&)> changed,
                QWidget* parent = nullptr);
    void setMacros(std::vector<Macro> list);
    const std::vector<Macro>& macros() const { return m_macros; }
    // Adds (or replaces, by name) and selects it.
    void save(const QString& name, const QString& text);
    bool remove(const QString& name);
    bool run(const QString& name);
    void select(int row);

private:
    void refresh();
    std::vector<Macro> m_macros;
    std::function<void(const QString&, const QString&)> m_run;
    std::function<void(const std::vector<Macro>&)> m_changed;
    QListWidget* m_list = nullptr;
    QLineEdit* m_name = nullptr;
    QPlainTextEdit* m_text = nullptr;
};
class MacroEditorPanel : public QWidget {
public:
    MacroEditorPanel(std::function<void(const QString& text)> run, std::function<void(const QString& name, const QString& text)> keep,
                     QWidget* parent = nullptr);
    QPlainTextEdit* editor() const { return m_text; }
    void runText();

private:
    std::function<void(const QString&)> m_run;
    std::function<void(const QString&, const QString&)> m_keep;
    QPlainTextEdit* m_text = nullptr;
};

// FileExplorer: a folder's files; a double click opens a .3dm and imports the others.
class FileExplorerPanel : public QWidget {
public:
    FileExplorerPanel(std::function<void(const QString& path)> open, QWidget* parent = nullptr);
    void setFolder(const QString& path);
    QString folder() const;
    void up();
    void activate(const QString& path);  // as a double click on it

private:
    std::function<void(const QString&)> m_open;
    QFileSystemModel* m_model = nullptr;
    QTreeView* m_tree = nullptr;
    QLineEdit* m_path = nullptr;
};

// BoxEdit: the selection's box, its centre and size typed; Apply changes the objects (one undo step).
class BoxEditPanel : public QWidget {
public:
    BoxEditPanel(std::function<std::optional<ON_BoundingBox>()> box, std::function<void(const ON_3dPoint& centre, const ON_3dVector& size)> apply,
                 QWidget* parent = nullptr);
    void refresh();  // from the selection
    void setValue(int field, double v);  // 0-2 centre x y z, 3-5 size x y z (Uniform keeps the proportions)
    double value(int field) const;
    void setUniform(bool on);
    void applyNow();
    bool hasBox() const { return m_box.has_value(); }

private:
    std::function<std::optional<ON_BoundingBox>()> m_getBox;
    std::function<void(const ON_3dPoint&, const ON_3dVector&)> m_apply;
    std::optional<ON_BoundingBox> m_box;
    QDoubleSpinBox* m_fields[6] = {};
    QCheckBox* m_uniform = nullptr;
    QPushButton* m_applyButton = nullptr;
    bool m_setting = false;
};

// MeshRepair / RepairTools: the selected mesh checked, each problem with the command that mends it, and the usual tools.
class MeshRepairPanel : public QWidget {
public:
    MeshRepairPanel(std::function<std::optional<std::pair<QString, dn::MeshRepairReport>>()> check,
                    std::function<void(const QString& command, const QString& args)> run, QWidget* parent = nullptr);
    void recheck();
    QStringList problems() const;      // the lines shown
    QStringList fixes() const;         // the commands their buttons run
    bool fix(int row);                 // runs the row's command

private:
    std::function<std::optional<std::pair<QString, dn::MeshRepairReport>>()> m_check;
    std::function<void(const QString&, const QString&)> m_run;
    QLabel* m_summary = nullptr;
    QVBoxLayout* m_rows = nullptr;
    std::vector<dn::RepairStep> m_steps;
};

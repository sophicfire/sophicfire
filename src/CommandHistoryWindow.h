// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CommandHistory's window (docs/commands/tools_files.md): every line the command line has shown this session, kept in step
// with it, searchable, copied or saved as a .txt. And Reset's settings work.

#include <QDialog>
#include <QStringList>
#include <functional>
#include <vector>

class QLineEdit;
class QListWidget;
class QTabWidget;
class QPlainTextEdit;
class QLabel;
class QSettings;

class CommandHistoryWindow : public QDialog {
public:
    explicit CommandHistoryWindow(QWidget* parent = nullptr);
    void setLines(const QStringList& lines);
    void appendLine(const QString& line);  // a new line said on the command line
    QString text() const;
    // The whole text (or the part selected) put on the clipboard.
    void copyText();
    // Written as UTF-8 text; false when the file cannot be written.
    bool saveTo(const QString& path) const;
    // Finds `what` after the cursor (from the top again when there is no more), selects it; false when nowhere.
    bool find(const QString& what);
    QLineEdit* searchField() const { return m_search; }
    QPlainTextEdit* view() const { return m_text; }
    // Save... asks for the file in the window that owns this one.
    void setSaveHandler(std::function<void()> f) { m_save = std::move(f); }

    // ---- Card 71D (docs/commands/batch71_blender_unreal.md, core/ActionLog.h): the "All actions" page, every action as a
    // command line (a note, which has no command form, in grey; an AI client's marked [AI]). Lines picked there are
    // saved as a macro (ReadCommandFile's format, also put in the Macros panel) or as a Python script for the Script
    // Editor.
    struct ActionRow {
        QString line;  // as in a macro: the command line, or "# note: ..."
        bool ai = false;
    };
    void setActions(const std::vector<ActionRow>& rows);
    void appendAction(const ActionRow& row);
    // The macro lines of the rows selected, in their order (every row when none is selected).
    QStringList selectedActionLines() const;
    void showActions();  // that page in front
    QTabWidget* tabs() const { return m_tabs; }
    QListWidget* actionsList() const { return m_actions; }
    // Save as Macro... / Save as Python...: the lines, and whether as Python.
    void setActionsSaveHandler(std::function<void(const QStringList&, bool)> f) { m_saveActions = std::move(f); }

private:
    QPlainTextEdit* m_text = nullptr;
    QLineEdit* m_search = nullptr;
    QLabel* m_found = nullptr;
    std::function<void()> m_save;
    QTabWidget* m_tabs = nullptr;
    QListWidget* m_actions = nullptr;
    std::function<void(const QStringList&, bool)> m_saveActions;
};

// Reset: what it puts back, as the confirmation says it.
QString resetExplanation();
// Every DNURBS setting removed (window place and size, panels, toolbars' state, snaps, Ortho, the gumball, nudge steps,
// shadows, soft editing, SubD display, capture options, the selection filter ...). Models and files are not settings and
// stay. Returns how many settings there were.
int resetSettings(QSettings& settings);

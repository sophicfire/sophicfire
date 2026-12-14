// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A code box for writing real scripts (2026-11-22, the user: the Python node's code box was far too bare to write code
// in): line numbers, the current line marked, Python or JavaScript colours, Tab / Shift+Tab indenting the lines,
// Return keeping the indent (one more after ':' or '{'), Cmd+/ commenting lines, the line an error names marked red.
// Used by the script nodes (side panel and their own window) and the Script Editor.

#include <QList>
#include <QPlainTextEdit>

#include <functional>

class QCompleter;
class QLabel;
class QStandardItemModel;
class QSyntaxHighlighter;

class CodeEditor : public QPlainTextEdit {
    Q_OBJECT
public:
    enum class Language { Python, JavaScript, Plain };
    explicit CodeEditor(QWidget* parent = nullptr, Language language = Language::Python);

    void setLanguage(Language language);
    Language language() const { return m_language; }
    // The line (from 1) an error names, marked red with its text as a tip; 0 clears it.
    void setErrorLine(int line, const QString& message = {});
    int errorLine() const { return m_errorLine; }
    // "line 12: NameError ..." (what the script nodes and the JavaScript engine report): 12, or 0.
    static int lineOfError(const QString& error);
    void goToLine(int line);

    int gutterWidth() const;
    void paintGutter(QPaintEvent* e);

    // Card 40A (docs/commands/batch40_plan.md): typing "dn." lists dn's functions (Ctrl+Space lists them too), the one
    // under the cursor with its form and a line on what it does. One list for both languages: run_code's dn as
    // describe_script_api gives it, in the language's names (Python: snake_case, options as keywords). The program
    // hands it in (CodeEditorApi.cpp); without it nothing is offered.
    struct ApiEntry {
        QString name;       // "circle", "surface_at", "arch.walls"
        QString signature;  // "dn.circle(center, radius, normal=..., xaxis=...)"
        QString summary;    // what it does
    };
    static void setApiSource(std::function<QList<ApiEntry>(Language)> source);
    static QList<ApiEntry> apiEntries(Language language);
    // The list showing now, and the line shown beside it (the tests read them).
    bool completionShown() const;
    QString completionTip() const;
    QStringList completionNames() const;

protected:
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void updateGutterWidth();
    void updateGutter(const QRect& rect, int dy);
    void markLines();
    void indentLines(bool in);
    void toggleComment();
    QString indentUnit() const { return QStringLiteral("    "); }
    // Card 40A: the dn. list.
    bool complete(bool force);
    void keyPressed(QKeyEvent* e, bool plain);  // the editing keys (indent, return, backspace ...)
    void insertCompletion(const QString& name);
    void showTip(const QString& name);
    QCompleter* m_completer = nullptr;
    QStandardItemModel* m_apiModel = nullptr;
    QLabel* m_tip = nullptr;
    QList<ApiEntry> m_api;
    Language m_apiLanguage = Language::Plain;

    QWidget* m_gutter = nullptr;
    QSyntaxHighlighter* m_highlighter = nullptr;
    Language m_language = Language::Python;
    int m_errorLine = 0;
};

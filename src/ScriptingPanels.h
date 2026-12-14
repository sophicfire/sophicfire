// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): the Script Editor window (ScriptEditor,
// EditPythonScript), the Plug-ins window (PlugIns, PlugInManager, PackageManager), Support and Tutorials. The window
// (MainWindowScripting.cpp) gives them their hooks: running a macro, starting Python, opening a help card.
#pragma once

#include <QDialog>
#include <QString>
#include <QWidget>
#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;

// ScriptEditor: a macro (one command per line, played as a command file is), a Python script (run by the computer's
// own python3, working the window through the control channel) or, card 39E, JavaScript (run_code's sandboxed engine in
// DNURBS itself, with `dn` and the p5-style creative library; one undo step); New, Open, Save, Save As, Run, Stop,
// Examples (JavaScript sketches) and the output.
// Card 39Q (docs/commands/batch39_plan.md, 2026-11-24, the user: "make it a window of its own"): a window of its own,
// not a page of the side panel, like a script node's code window (NodeScriptWindow.cpp): a large code box, the output
// under it (a splitter), Cmd+Return runs, the line an error names marked and a click on the message going there. Closing
// it only hides it (the script stays for the next time); its size, place and splitter are remembered.
class ScriptEditorWindow : public QWidget {
public:
    enum class Language { Macro, Python, JavaScript };
    struct Hooks {
        std::function<void(const QString& text, const QString& name)> runMacro;
        // `path`: the script's file (empty while unsaved); `text`: what the editor holds now.
        std::function<void(const QString& path, const QString& text)> runPython;
        std::function<void()> stop;
        // Card 39E: JavaScript run in DNURBS (the window's model, one undo step); the text for the output, `failed` and the
        // script's line the error came from (0: none).
        std::function<QString(const QString& text, bool& failed, int& line)> runJavaScript;
        // Where Open and Save As start (the scripts folder).
        std::function<QString()> folder;
        // Card CODEGEN (docs/commands/code_generators.md): the JavaScript saved in the model as a code generator (its
        // parameters from its "// @param" lines), run once; the text for the output. Null: no button.
        std::function<QString(const QString& text, bool& failed)> saveGenerator;
    };
    explicit ScriptEditorWindow(Hooks hooks, QWidget* parent = nullptr);

    static Language languageOfFile(const QString& path);  // .py: Python; .js: JavaScript; anything else: Macro
    // The name a Python script runs under (its file's, or untitled.py): the traceback lines naming it are the script's.
    QString runName() const;

    // Shown (where it was last time), brought to the front and the code box given the keys.
    void present();
    void newScript(Language language);
    void clearOutput();  // card 77G: the output emptied (its Clear Output button; New does it too)
    bool openFile(const QString& path, QString* error = nullptr);
    bool saveTo(const QString& path, QString* error = nullptr);
    void setLanguage(Language language);
    Language language() const { return m_language; }
    QString path() const { return m_path; }
    bool modified() const;
    QPlainTextEdit* editor() const { return m_text; }
    QTextBrowser* output() const { return m_output; }
    // An error's text: its line (a Python traceback's line in this script, or JavaScript's "line N:") marked in the code
    // and made a link in the output that goes there.
    void appendOutput(const QString& text, bool error = false);
    // What a click on the output's link `href` ("line:12") does: the code's line 12 shown, with the cursor on it.
    void outputLinkClicked(const QString& href);
    // Run and Stop as their buttons do; the window says when a Python script ends (setRunning(false)).
    void run();
    void stop();
    void setRunning(bool running);
    // Card 39E: an example sketch (creativeExamples()) as a new JavaScript script; false when there is none by that name.
    bool openExample(const QString& name);
    bool running() const { return m_running; }
    QPushButton* runButton() const { return m_runB; }
    QPushButton* stopButton() const { return m_stopB; }
    QPushButton* generatorButton() const { return m_genB; }  // card CODEGEN
    void saveAsGenerator();

protected:
    void closeEvent(QCloseEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void openAsked();
    void saveAsked(bool as);
    void updateTitle();
    void remember() const;  // size, place and splitter (QSettings scriptEditor/...)

    Hooks m_hooks;
    Language m_language = Language::Macro;
    QString m_path;
    bool m_running = false;
    QComboBox* m_languageBox = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QTextBrowser* m_output = nullptr;
    QSplitter* m_split = nullptr;
    QLabel* m_where = nullptr;
    QPushButton* m_runB = nullptr;
    QPushButton* m_stopB = nullptr;
    QPushButton* m_genB = nullptr;  // card CODEGEN: Save as Generator (JavaScript)
};

// PlugIns / PlugInManager / PackageManager: what DNURBS is made of. Modules (the registry's command groups, how many of
// their commands are done), libraries and their versions, and a page on packages (there is no package server; scripts
// and macros are how DNURBS is extended).
struct ModuleRow {
    QString name;  // e.g. "Curves"
    QString key;   // the registry's group, e.g. "curve"
    int done = 0, total = 0;
};
struct LibraryRow {
    QString name, version;
};
class PlugInsDialog : public QDialog {
public:
    enum Page { Modules = 0, Libraries = 1, Packages = 2 };
    PlugInsDialog(std::vector<ModuleRow> modules, std::vector<LibraryRow> libraries, const QString& scriptsFolder,
                  std::function<void()> openScriptsFolder, QWidget* parent = nullptr);
    void showPage(Page page);
    int page() const;
    int moduleCount() const;
    QString moduleText(int row, int column) const;
    int libraryCount() const;
    QString libraryText(int row, int column) const;

private:
    QTabWidget* m_tabs = nullptr;
    QTreeWidget* m_modules = nullptr;
    QTreeWidget* m_libraries = nullptr;
};

// Support: where to get help (our own command cards, System Info), and a report to copy for a question or a bug.
class SupportDialog : public QDialog {
public:
    SupportDialog(std::function<void()> commandHelp, std::function<void()> systemInfo, std::function<QString()> report,
                  QWidget* parent = nullptr);
    void copyReport();  // as its button does: the report on the clipboard

private:
    std::function<QString()> m_report;
};

// Tutorials: lessons, each one of our own command cards; a double click (or Open) shows the card in CommandHelp.
struct Lesson {
    QString title, summary, card;  // card: its file in docs/commands
};
std::vector<Lesson> tutorialLessons();
class TutorialsDialog : public QDialog {
public:
    TutorialsDialog(std::vector<Lesson> lessons, std::function<void(const QString& card)> open, QWidget* parent = nullptr);
    int count() const;
    void openRow(int row);

private:
    std::vector<Lesson> m_lessons;
    std::function<void(const QString&)> m_open;
    QListWidget* m_list = nullptr;
};

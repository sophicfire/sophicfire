// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md, section 5 rows 1, 2, 5-7, 10, 11): the
// Script Editor panel, the Plug-ins window, Support, Tutorials and ExportRuiFile's file, driven through their hooks.
// Called from the panel tests' main (tests/test_layers_panel.cpp). Python itself (rows 3, 4) is checked in the app.
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QAction>
#include <QToolButton>
#include <cstdio>

#include "ProgramOptions.h"
#include "CodeEditor.h"
#include "Language.h"
#include "ScriptingPanels.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_scripting_panels.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void scriptingPanelsChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QTemporaryDir scratch;
    using Lang = ScriptEditorWindow::Language;

    // ---- Rows 1 and 2: a macro run and kept; Python handed to the window with the file's path.
    {
        QString macroText, macroName, pyPath, pyText;
        int stops = 0;
        ScriptEditorWindow::Hooks hooks;
        hooks.runMacro = [&](const QString& t, const QString& n) { macroText = t, macroName = n; };
        hooks.runPython = [&](const QString& p, const QString& t) { pyPath = p, pyText = t; };
        hooks.stop = [&] { ++stops; };
        hooks.folder = [&] { return scratch.path(); };
        QString jsText;
        bool jsFail = false;
        hooks.runJavaScript = [&](const QString& t, bool& failed, int& line) {
            jsText = t;
            failed = jsFail;
            line = jsFail ? 2 : 0;
            return jsFail ? QStringLiteral("line 2: Error: boom") : QStringLiteral("objects: 1 new");
        };
        ScriptEditorWindow p(hooks);
        CHECK(p.language() == Lang::Macro && p.path().isEmpty());
        p.run();  // nothing written: nothing run
        CHECK(macroText.isEmpty());
        p.editor()->insertPlainText(QStringLiteral("Circle 0,0,0 5\nCircle 10,0,0 3\n"));  // as typed
        CHECK(p.modified());
        p.run();
        CHECK(macroText.startsWith(QStringLiteral("Circle 0,0,0 5")) && macroName == QStringLiteral("script") && pyText.isEmpty());
        const QString two = QDir(scratch.path()).filePath(QStringLiteral("two.txt"));
        CHECK(p.saveTo(two) && !p.modified() && p.path() == QFileInfo(two).absoluteFilePath());
        p.newScript(Lang::Macro);
        CHECK(p.editor()->toPlainText().isEmpty() && p.path().isEmpty());
        CHECK(p.openFile(two) && p.editor()->toPlainText().contains(QStringLiteral("Circle 10,0,0 3")) && p.language() == Lang::Macro);
        p.run();
        CHECK(macroName == QStringLiteral("two.txt"));
        // A .py file opens as Python and runs through the window's hook, with its path.
        const QString py = QDir(scratch.path()).filePath(QStringLiteral("hello.py"));
        {
            QFile f(py);
            CHECK(f.open(QIODevice::WriteOnly) && f.write("import dnurbs\nprint('hi')\n") > 0);
        }
        CHECK(ScriptEditorWindow::languageOfFile(py) == Lang::Python && ScriptEditorWindow::languageOfFile(two) == Lang::Macro);
        CHECK(p.openFile(py) && p.language() == Lang::Python);
        CHECK(p.findChild<QComboBox*>(QStringLiteral("scriptLanguage"))->currentIndex() == 1);
        p.run();
        CHECK(pyPath == QFileInfo(py).absoluteFilePath() && pyText.contains(QStringLiteral("import dnurbs")));
        // While it runs: Run greyed, Stop live; Stop asks the window.
        p.setRunning(true);
        CHECK(!p.runButton()->isEnabled() && p.stopButton()->isEnabled());
        pyText.clear();
        p.run();  // not twice at once
        CHECK(pyText.isEmpty());
        p.stopButton()->click();
        CHECK(stops == 1);
        p.setRunning(false);
        CHECK(p.runButton()->isEnabled() && !p.stopButton()->isEnabled());
        p.appendOutput(QStringLiteral("hi\n"));
        p.appendOutput(QStringLiteral("Traceback"), true);
        CHECK(p.output()->toPlainText().contains(QStringLiteral("hi")) && p.output()->toPlainText().contains(QStringLiteral("Traceback")));
        CHECK(!p.openFile(QDir(scratch.path()).filePath(QStringLiteral("missing.py"))));
        // The language box switches what Run does.
        p.newScript(Lang::Python);
        p.setLanguage(Lang::Macro);
        p.editor()->setPlainText(QStringLiteral("SelAll"));
        macroText.clear();
        p.run();
        CHECK(macroText == QStringLiteral("SelAll"));
        // Card 39E: JavaScript runs through the window's own engine; its error line is marked; examples open as new sketches.
        CHECK(ScriptEditorWindow::languageOfFile(QStringLiteral("a.js")) == Lang::JavaScript);
        p.setLanguage(Lang::JavaScript);
        CHECK(p.findChild<QComboBox*>(QStringLiteral("scriptLanguage"))->currentIndex() == 2);
        p.editor()->setPlainText(QStringLiteral("circle(0, 0, 10);"));
        macroText.clear();
        p.run();
        CHECK(jsText == QStringLiteral("circle(0, 0, 10);") && macroText.isEmpty() && p.output()->toPlainText().contains(QStringLiteral("1 new")));
        jsFail = true;
        p.editor()->setPlainText(QStringLiteral("circle(0, 0, 10);\nthrow new Error('boom');"));
        p.run();
        auto* code = qobject_cast<CodeEditor*>(p.editor());
        CHECK(code && code->errorLine() == 2 && code->language() == CodeEditor::Language::JavaScript);
        CHECK(p.openExample(QStringLiteral("circle_packing")) && p.language() == Lang::JavaScript &&
              p.editor()->toPlainText().contains(QStringLiteral("circle(")) && !p.modified());
        CHECK(!p.openExample(QStringLiteral("no_such_example")));
        CHECK(p.findChild<QPushButton*>(QStringLiteral("scriptExamples")) != nullptr);
    }

    // ---- Card 39Q: a window of its own, like a script node's code window.
    {
        QSettings().remove(QStringLiteral("scriptEditor"));
        QString macroText, pyText;
        QString jsText;
        ScriptEditorWindow::Hooks hooks;
        hooks.runMacro = [&](const QString& t, const QString&) { macroText = t; };
        hooks.runPython = [&](const QString&, const QString& t) { pyText = t; };
        hooks.runJavaScript = [&](const QString& t, bool& failed, int& line) {
            jsText = t;
            failed = t.contains(QStringLiteral("throw"));
            line = failed ? 3 : 0;
            return failed ? QStringLiteral("line 3: Error: boom") : QStringLiteral("objects: 1 new");
        };
        QWidget owner;  // the main window's place: the editor is its own window, not a widget inside it
        auto* w = new ScriptEditorWindow(hooks, &owner);
        // A tool window of its owner since 2026-12-01: it floats above the main window (FloatAboveMain.h).
        CHECK(w->isWindow() && w->windowType() == Qt::Tool && !w->isModal() && w->testAttribute(Qt::WA_MacAlwaysShowToolWindow));
        CHECK(w->objectName() == QStringLiteral("scriptEditorWindow"));
        CHECK(w->windowTitle().startsWith(qtr("Script Editor")) && w->windowTitle().contains(qtr("Macro")));
        CHECK(w->width() >= 800 && w->height() >= 600);  // as large as a node's code window the first time
        auto* code = qobject_cast<CodeEditor*>(w->editor());
        CHECK(code != nullptr);
        CHECK(w->findChild<QSplitter*>(QStringLiteral("scriptSplit")) != nullptr);
        for (const char* name : {"scriptRun", "scriptStop", "scriptClose", "scriptLanguage", "scriptOutput", "scriptWhere"})
            CHECK(w->findChild<QWidget*>(QString::fromLatin1(name)) != nullptr);
        w->present();
        QApplication::processEvents();
        CHECK(w->isVisible());

        // Each language runs a line; Cmd+Return runs as Run does.
        auto pressRunKeys = [&] {
            for (QAction* a : w->actions())
                if (a->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_Return))) a->trigger();
        };
        w->setLanguage(ScriptEditorWindow::Language::Macro);
        w->editor()->setPlainText(QStringLiteral("Circle 0,0,0 5"));
        pressRunKeys();
        CHECK(macroText == QStringLiteral("Circle 0,0,0 5"));
        w->setLanguage(ScriptEditorWindow::Language::Python);
        CHECK(w->windowTitle().contains(QStringLiteral("Python")) && code->language() == CodeEditor::Language::Python);
        w->editor()->setPlainText(QStringLiteral("import dnurbs\nx = 1\nprint(y)\n"));
        w->runButton()->click();
        CHECK(pyText.contains(QStringLiteral("print(y)")));
        // A Python traceback: the script's line (not the dnurbs module's) marked, and a link to it.
        w->appendOutput(QStringLiteral("Traceback (most recent call last):\n  File \"/tmp/x/untitled.py\", line 3, in <module>\n"
                                       "  File \"/tmp/x/lib/dnurbs.py\", line 40, in command\nNameError: name 'y' is not defined"),
                        true);
        CHECK(code->errorLine() == 3);
        CHECK(w->output()->toHtml().contains(QStringLiteral("line:3")) && !w->output()->toHtml().contains(QStringLiteral("line:40")));
        code->goToLine(1);
        w->outputLinkClicked(QStringLiteral("line:3"));
        CHECK(code->textCursor().blockNumber() == 2);
        w->setLanguage(ScriptEditorWindow::Language::JavaScript);
        w->editor()->setPlainText(QStringLiteral("circle(0, 0, 10);"));
        pressRunKeys();
        CHECK(jsText == QStringLiteral("circle(0, 0, 10);") && code->errorLine() == 0);
        w->editor()->setPlainText(QStringLiteral("circle(0, 0, 10);\nlet a = 1;\nthrow new Error('boom');"));
        w->runButton()->click();
        CHECK(code->errorLine() == 3 && w->output()->toHtml().contains(QStringLiteral("line:3")));
        code->goToLine(1);
        w->outputLinkClicked(QStringLiteral("line:3"));
        CHECK(code->textCursor().blockNumber() == 2);
        w->runButton()->click();  // run again: the old mark goes until the error comes back
        CHECK(code->errorLine() == 3);

        // Closed with its Close button, it only hides: opened again, the script and its language are still there; its
        // size is remembered.
        w->resize(w->width(), 560);  // the offscreen test screen is 800 x 600: restoreGeometry keeps a window on it
        const QString kept = w->editor()->toPlainText();
        for (QPushButton* b : w->findChildren<QPushButton*>())
            if (b->objectName() == QStringLiteral("scriptClose")) b->click();
        QApplication::processEvents();
        CHECK(!w->isVisible() && w->editor()->toPlainText() == kept);
        CHECK(QSettings().contains(QStringLiteral("scriptEditor/geometry")) && QSettings().contains(QStringLiteral("scriptEditor/split")));
        w->present();
        QApplication::processEvents();
        CHECK(w->isVisible() && w->editor()->toPlainText() == kept && w->language() == ScriptEditorWindow::Language::JavaScript);
        w->close();
        delete w;
        auto* again = new ScriptEditorWindow(hooks, &owner);  // a new start of the program: where it was left
        CHECK(again->height() == 560);  // not the first time's 680 (its width: at least its buttons', kept on the small test screen)
        delete again;
        QSettings().remove(QStringLiteral("scriptEditor"));
    }

    // ---- Rows 5 and 6: the Plug-ins window; PackageManager opens on its Packages page.
    {
        bool opened = false;
        PlugInsDialog d({{QStringLiteral("Curves"), QStringLiteral("curve"), 120, 140}, {QStringLiteral("SubD"), QStringLiteral("subd"), 60, 61}},
                        {{QStringLiteral("DNURBS"), QStringLiteral("0.0.1")}, {QStringLiteral("openNURBS"), QStringLiteral("8")}},
                        scratch.path(), [&] { opened = true; });
        CHECK(d.moduleCount() == 2 && d.moduleText(0, 0) == QStringLiteral("Curves") && d.moduleText(0, 1) == QStringLiteral("120 / 140"));
        CHECK(d.libraryCount() == 2 && d.libraryText(1, 0) == QStringLiteral("openNURBS"));
        CHECK(d.page() == PlugInsDialog::Modules);
        d.showPage(PlugInsDialog::Packages);
        CHECK(d.page() == PlugInsDialog::Packages);
        for (QPushButton* b : d.findChildren<QPushButton*>())
            if (b->text().contains(QStringLiteral("Folder")) || b->text().contains(QStringLiteral("文件夹"))) b->click();
        CHECK(opened);
    }

    // ---- Row 10: Support's report on the clipboard; its buttons reach the window.
    {
        int help = 0, info = 0;
        SupportDialog d([&] { ++help; }, [&] { ++info; }, [] { return QStringLiteral("DNURBS 0.0.1\nCircle"); });
        d.copyReport();
        CHECK(QApplication::clipboard()->text() == QStringLiteral("DNURBS 0.0.1\nCircle"));
        CHECK(d.findChildren<QPushButton*>().size() >= 3);
    }

    // ---- Row 11: Tutorials, each lesson one of our own cards (all of them there); a row opens its card.
    {
        QString card;
        const std::vector<Lesson> lessons = tutorialLessons();
        TutorialsDialog d(lessons, [&](const QString& c) { card = c; });
        CHECK(d.count() == int(lessons.size()) && d.count() >= 10);
        d.openRow(0);
        CHECK(card == QStringLiteral("line.md"));
        d.openRow(99);
        CHECK(card == QStringLiteral("line.md"));
#ifdef DNURBS_SOURCE_DIR
        for (const Lesson& l : lessons) {
            const bool there = QFileInfo::exists(QStringLiteral(DNURBS_SOURCE_DIR "/docs/commands/") + l.card);
            if (!there) std::printf("  missing card %s\n", qPrintable(l.card));
            CHECK(there);
        }
#endif
    }

    // ---- Row 7: ExportRuiFile writes the interface's settings; OptionsImport puts back those and nothing else.
    {
        namespace opt = dn::options;
        const QByteArray oldDir = qgetenv("DNURBS_SETTINGS_DIR");
        const QString oldOrg = QCoreApplication::organizationName(), oldApp = QCoreApplication::applicationName();
        QCoreApplication::setOrganizationName(QStringLiteral("DNURBS-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("scripting-panels"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, scratch.path());
        QSettings().clear();
        {
            QSettings s;
            s.setValue(QStringLiteral("toolbars/hidden"), QStringList{QStringLiteral("tb.render_tools")});
            s.beginWriteArray(QStringLiteral("macros"), 1);
            s.setArrayIndex(0);
            s.setValue(QStringLiteral("name"), QStringLiteral("two circles"));
            s.setValue(QStringLiteral("text"), QStringLiteral("Circle 0,0,0 5"));
            s.endArray();
            s.setValue(QStringLiteral("osnap/end"), true);  // not the interface's
        }
        CHECK(opt::interfaceKey(QStringLiteral("macros/1/name")) && opt::interfaceKey(QStringLiteral("toolbars/hidden")));
        CHECK(!opt::interfaceKey(QStringLiteral("osnap/end")) && !opt::interfaceKey(QStringLiteral("window/geometry")));
        const QString file = QDir(scratch.path()).filePath(QStringLiteral("DNURBS-interface.json"));
        int n = 0;
        CHECK(opt::exportInterface(file, nullptr, &n) && n >= 4);
        {
            QFile f(file);
            CHECK(f.open(QIODevice::ReadOnly));
            const QByteArray all = f.readAll();
            CHECK(all.contains("DNURBS interface") && all.contains("two circles") && !all.contains("osnap"));
        }
        // Changed afterwards: toolbar shown, macro gone, a snap set otherwise.
        {
            QSettings s;
            s.remove(QStringLiteral("toolbars/hidden"));
            s.remove(QStringLiteral("macros"));
            s.setValue(QStringLiteral("osnap/end"), false);
        }
        opt::ImportReport report;
        CHECK(opt::importOptions(file, report));
        CHECK(report.interfaceFile && report.read >= 4);
        {
            QSettings s;
            CHECK(s.value(QStringLiteral("toolbars/hidden")).toStringList() == QStringList{QStringLiteral("tb.render_tools")});
            CHECK(s.beginReadArray(QStringLiteral("macros")) == 1);
            s.setArrayIndex(0);
            CHECK(s.value(QStringLiteral("name")).toString() == QStringLiteral("two circles"));
            s.endArray();
            CHECK(s.value(QStringLiteral("osnap/end")).toBool() == false);  // the other settings untouched
        }
        // A settings file (OptionsExport's) still reads as one, not as an interface file.
        const QString settingsFile = QDir(scratch.path()).filePath(QStringLiteral("settings.json"));
        CHECK(opt::exportOptions(settingsFile));
        opt::ImportReport r2;
        CHECK(opt::importOptions(settingsFile, r2) && !r2.interfaceFile);
        QSettings().clear();
        QCoreApplication::setOrganizationName(oldOrg);
        QCoreApplication::setApplicationName(oldApp);
        if (oldDir.isEmpty()) qunsetenv("DNURBS_SETTINGS_DIR");
        else qputenv("DNURBS_SETTINGS_DIR", oldDir);
    }

    // ---- Card 40A: typing "dn." lists dn's functions (the one list, src/CodeEditorApi.cpp), each language in its names.
    {
        QWidget top;
        auto* ed = new CodeEditor(&top, CodeEditor::Language::Python);
        top.resize(600, 400);
        ed->resize(600, 400);
        top.show();
        QApplication::processEvents();
        auto type = [&](const QString& text) {
            for (QChar c : text) {
                QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
                QApplication::sendEvent(ed, &press);
            }
            QApplication::processEvents();
        };
        auto key = [&](int k) {
            QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
            QWidget* target = ed->completionShown() ? QApplication::activePopupWidget() : nullptr;
            QApplication::sendEvent(target ? target : static_cast<QWidget*>(ed), &press);
            QApplication::processEvents();
        };
        const QList<CodeEditor::ApiEntry> py = CodeEditor::apiEntries(CodeEditor::Language::Python);
        const QList<CodeEditor::ApiEntry> js = CodeEditor::apiEntries(CodeEditor::Language::JavaScript);
        auto find = [](const QList<CodeEditor::ApiEntry>& l, const char* name) {
            for (const CodeEditor::ApiEntry& e : l)
                if (e.name == QString::fromUtf8(name)) return e;
            return CodeEditor::ApiEntry{};
        };
        std::printf("    dn. list: %d Python, %d JavaScript\n", int(py.size()), int(js.size()));
        CHECK(py.size() > 80 && js.size() > 80);
        CHECK(find(js, "surfaceAt").signature == QStringLiteral("dn.surfaceAt(surface, u, v, {normalized, face})"));
        CHECK(find(py, "surface_at").signature == QStringLiteral("dn.surface_at(surface, u, v, normalized=..., face=...)"));
        CHECK(find(py, "interp_curve").summary == find(js, "interpCurve").summary && !find(py, "interp_curve").summary.isEmpty());
        CHECK(!find(py, "extrude_sub_d").name.isEmpty() && !find(py, "map").name.isEmpty() && find(js, "map").name.isEmpty());
        CHECK(!find(js, "arch.walls").name.isEmpty() && !find(py, "arch.walls").name.isEmpty());
        type(QStringLiteral("c = dn.surf"));
        CHECK(ed->completionShown());
        CHECK(ed->completionNames().contains(QStringLiteral("surface_at")) && !ed->completionNames().contains(QStringLiteral("circle")));
        std::printf("    tip: %s\n", qPrintable(ed->completionTip()));
        CHECK(ed->completionTip().contains(QStringLiteral("dn.surface")));
        key(Qt::Key_Return);
        CHECK(!ed->completionShown());
        CHECK(ed->toPlainText().startsWith(QStringLiteral("c = dn.surface")) && !ed->toPlainText().contains(u'\n'));
        std::printf("    after Return: %s\n", qPrintable(ed->toPlainText()));
        type(QStringLiteral("(s, 0.5, 0.5)\n"));
        CHECK(!ed->completionShown());
        // JavaScript: camelCase names; Escape closes the list; "dn" alone, or "xdn.", offers nothing.
        ed->setLanguage(CodeEditor::Language::JavaScript);
        ed->setPlainText(QString());
        type(QStringLiteral("const k = dn.closestP"));
        CHECK(ed->completionShown() && ed->completionNames() == QStringList{QStringLiteral("closestPoint")});
        key(Qt::Key_Escape);
        CHECK(!ed->completionShown() && ed->toPlainText() == QStringLiteral("const k = dn.closestP"));
        ed->setPlainText(QString());
        type(QStringLiteral("xdn."));
        CHECK(!ed->completionShown());
    }
}

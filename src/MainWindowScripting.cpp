// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): the window's side. ScriptEditor and
// EditPythonScript (a window of its own since card 39Q, before that a panel in the right-hand stack; a macro plays as a command file does, a Python script runs in the
// computer's own python3 and works this window through the control channel), PlugIns / PlugInManager / PackageManager
// (what DNURBS is made of), ExportRuiFile (the interface's settings to a file OptionsImport reads back), Hyperlink's Open
// (the core command asks the window), Support and Tutorials (our own help cards).

#include "MainWindow.h"
#include "Language.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <map>

#include "ControlServer.h"
#include "ProgramOptions.h"
#include "ScriptingPanels.h"
#include "ViewsWindowsPanels.h"
#include "core/Hyperlink.h"
#include "core/SolidKernel.h"

namespace {
QString unquotedArg(QString s)
{
    s = s.trimmed();
    if (s.size() > 1 && s.startsWith(u'"') && s.endsWith(u'"')) s = s.mid(1, s.size() - 2);
    return s;
}

// The registry's command groups, named for people.
QString moduleName(const QString& key)
{
    const std::map<QString, QString> names = {
        {QStringLiteral("app"), qtr("Application")},       {QStringLiteral("file"), qtr("Files")},
        {QStringLiteral("edit"), qtr("Editing")},          {QStringLiteral("view"), qtr("Views")},
        {QStringLiteral("curve"), qtr("Curves")},          {QStringLiteral("surface"), qtr("Surfaces")},
        {QStringLiteral("subd"), QStringLiteral("SubD")},  {QStringLiteral("solid"), qtr("Solids")},
        {QStringLiteral("mesh"), qtr("Meshes")},           {QStringLiteral("drafting"), qtr("Drafting")},
        {QStringLiteral("transform"), qtr("Transforms")},  {QStringLiteral("tools"), qtr("Tools")},
        {QStringLiteral("analyze"), qtr("Analysis")},      {QStringLiteral("render"), qtr("Rendering")},
        {QStringLiteral("window"), qtr("Windows")},        {QStringLiteral("help"), qtr("Help")},
        {QStringLiteral("cplane"), qtr("Construction planes")}, {QStringLiteral("display"), qtr("Display")},
        {QStringLiteral("select"), qtr("Selection")},      {QStringLiteral("dim"), qtr("Dimensions")},
    };
    if (auto it = names.find(key); it != names.end()) return it->second;
    QString n = key;
    if (!n.isEmpty()) n[0] = n[0].toUpper();
    return n;
}
}  // namespace

void MainWindow::installScriptingHooks()
{
    // Hyperlink's Open: in the system's browser or mail program; only the schemes Hyperlink keeps.
    m_runner.setOpenUrl([](const std::string& url) {
        if (!dn::hyperlinkOpens(url)) return false;
        return QDesktopServices::openUrl(QUrl(QString::fromStdString(url), QUrl::StrictMode));
    });
    // The scripts' temporary folder goes when DNURBS quits; a running script is stopped with the window.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        if (m_scriptProcess && m_scriptProcess->state() != QProcess::NotRunning) m_scriptProcess->kill();
        delete m_scriptTemp;
        m_scriptTemp = nullptr;
    });
}

ScriptEditorWindow* MainWindow::scriptEditor()
{
    // Card 39Q: a window of its own (no longer a page of the side panel), made the first time it is wanted and then kept:
    // closing it hides it, so the script is there when it opens again.
    if (m_scriptEditor) return m_scriptEditor;
    ScriptEditorWindow::Hooks hooks;
    hooks.runMacro = [this](const QString& text, const QString& name) {
        playScriptLines(text, name);
        m_scriptEditor->appendOutput(qtr("Macro %1 started (its lines show on the command line).", name));
    };
    hooks.runPython = [this](const QString& path, const QString& text) { runPythonScript(path, text); };
    hooks.stop = [this] { stopScript(); };
    hooks.runJavaScript = [this](const QString& text, bool& failed, int& line) { return runEditorJavaScript(text, failed, line); };  // card 39E
    hooks.saveGenerator = [this](const QString& text, bool& failed) { return saveEditorGenerator(text, failed); };  // card CODEGEN
    hooks.folder = [this] {
        QDir().mkpath(scriptsFolder());
        return scriptsFolder();
    };
    m_scriptEditor = new ScriptEditorWindow(std::move(hooks), this);
    return m_scriptEditor;
}

void MainWindow::playScriptLines(const QString& text, const QString& name)
{
    if (!m_player) return;
    const bool ai = aiOrigin();  // card PAUSEAI: lines an AI client plays (run_command, batch, a plan)
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (m_player->playing()) m_player->stop(qtr("stopped: another macro started").toStdString());
    m_aiLines = ai;
    m_player->play(dn::commandFileLines(text.toStdString()), (name.isEmpty() ? qtr("macro") : name).toStdString());
}

bool MainWindow::scriptLinesPlaying() const { return m_player && m_player->playing(); }

bool MainWindow::scriptDriven() const { return (m_control && m_control->current()) || scriptLinesPlaying(); }

QString MainWindow::scriptsFolder() const
{
    // A run with its own settings folder keeps its scripts there too.
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    if (!own.isEmpty()) return QDir(own).filePath(QStringLiteral("scripts"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("scripts"));
}

QString MainWindow::pythonExecutable() const
{
    const QString set = QSettings().value(QStringLiteral("scripting/python")).toString();
    if (!set.isEmpty() && QFileInfo(set).isExecutable()) return set;
#ifdef Q_OS_WIN
    // The places python.org's installer uses, newest first, then the PATH; never the Store's stand-in (in WindowsApps),
    // which is there without any Python and opens the Store.
    for (const QString& root : {qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs/Python"), qEnvironmentVariable("ProgramFiles")}) {
        QStringList versions = QDir(root).entryList({QStringLiteral("Python3*")}, QDir::Dirs);
        std::sort(versions.begin(), versions.end(), [](const QString& a, const QString& b) { return a.mid(7).toInt() > b.mid(7).toInt(); });
        for (const QString& v : versions)
            if (const QString exe = root + u'/' + v + QStringLiteral("/python.exe"); QFileInfo(exe).isFile()) return QDir::cleanPath(exe);
    }
    for (const QString& dir : qEnvironmentVariable("PATH").split(u';', Qt::SkipEmptyParts))
        if (const QString exe = QDir(dir).filePath(QStringLiteral("python.exe")); !dir.contains(QStringLiteral("WindowsApps")) && QFileInfo(exe).isFile())
            return QDir::cleanPath(exe);
    return {};
#endif
    // A program started from the Dock sees a short PATH: the usual places first.
    QString found = QStandardPaths::findExecutable(QStringLiteral("python3"), {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")});
    if (found.isEmpty()) found = QStandardPaths::findExecutable(QStringLiteral("python3"));
    return found;
}

void MainWindow::runPythonScript(const QString& path, const QString& text)
{
    if (m_scriptProcess && m_scriptProcess->state() != QProcess::NotRunning) return;
    const QString python = pythonExecutable();
    if (python.isEmpty()) {
        m_scriptEditor->appendOutput(qtr("No python3 found. Install Python 3, or put its path in the setting scripting/python."), true);
        return;
    }
    // The script works this window through the control channel: on for it (asked), off again after.
    m_scriptTurnedOnControl = false;
    if (!aiControl()) {
        const auto answer = QMessageBox::question(
            this, qtr("Run Python Script"),
            qtr("This script works Sophicfire through the control channel (as an AI client would). Turn on Allow AI Control while it "
                "runs? It is turned off again when the script ends."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer != QMessageBox::Yes) {
            m_scriptEditor->appendOutput(qtr("Not run: AI control stays off."));
            return;
        }
        setAiControl(true);
        if (!aiControl()) {
            m_scriptEditor->appendOutput(qtr("Not run: AI control could not start (see the command line)."), true);
            return;
        }
        m_scriptTurnedOnControl = true;
    }
    // The helper module and the script's text, in a folder of our own for this run of DNURBS.
    if (!m_scriptTemp) m_scriptTemp = new QTemporaryDir(QDir::temp().filePath(QStringLiteral("dnurbs-scripts-XXXXXX")));
    if (!m_scriptTemp->isValid()) {
        scriptFinished(qtr("cannot make a temporary folder"));
        return;
    }
    const QString lib = m_scriptTemp->filePath(QStringLiteral("lib"));
    QDir().mkpath(lib);
    {
        QFile in(QStringLiteral(":/scripting/dnurbs.py"));
        QFile out(QDir(lib).filePath(QStringLiteral("dnurbs.py")));
        if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(in.readAll());
    }
    const QString name = path.isEmpty() ? QStringLiteral("untitled.py") : QFileInfo(path).fileName();
    const QString file = m_scriptTemp->filePath(name);
    {
        QFile out(file);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(text.toUtf8()) < 0) {
            scriptFinished(qtr("cannot write %1", file));
            return;
        }
    }
    delete m_scriptProcess;
    m_scriptProcess = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DNURBS_CONTROL_SOCKET"), m_control ? m_control->path() : QString());
    const QString oldPath = env.value(QStringLiteral("PYTHONPATH"));
    env.insert(QStringLiteral("PYTHONPATH"), oldPath.isEmpty() ? lib : lib + QDir::listSeparator() + oldPath);
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    env.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
    m_scriptProcess->setProcessEnvironment(env);
    QString work = path.isEmpty() ? scriptsFolder() : QFileInfo(path).absolutePath();
    QDir().mkpath(work);
    m_scriptProcess->setWorkingDirectory(work);
    QProcess* p = m_scriptProcess;
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p] { m_scriptEditor->appendOutput(QString::fromUtf8(p->readAllStandardOutput())); });
    connect(p, &QProcess::readyReadStandardError, this, [this, p] { m_scriptEditor->appendOutput(QString::fromUtf8(p->readAllStandardError()), true); });
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
        if (p != m_scriptProcess) return;
        scriptFinished(m_scriptStopped ? qtr("stopped") : status == QProcess::CrashExit ? qtr("ended abnormally") : qtr("ended (exit code %1)", code));
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (p == m_scriptProcess && e == QProcess::FailedToStart) scriptFinished(qtr("could not start %1", p->program()));
    });
    m_scriptStopped = false;
    m_scriptEditor->setRunning(true);
    m_scriptEditor->appendOutput(qtr("Running %1 with %2", name, python));
    say(qtr("Script %1 started.", name));
    p->start(python, {QStringLiteral("-u"), file});
}

void MainWindow::stopScript()
{
    if (m_player && m_player->playing()) m_player->stop(qtr("stopped").toStdString());
    if (!m_scriptProcess || m_scriptProcess->state() == QProcess::NotRunning) return;
    m_scriptStopped = true;
    m_scriptProcess->terminate();
    QProcess* p = m_scriptProcess;
    QTimer::singleShot(1500, p, [p] {
        if (p->state() != QProcess::NotRunning) p->kill();
    });
}

void MainWindow::scriptFinished(const QString& how)
{
    if (m_scriptEditor) {
        m_scriptEditor->setRunning(false);
        m_scriptEditor->appendOutput(qtr("Script %1.", how));
    }
    say(qtr("Script %1.", how));
    if (m_scriptTurnedOnControl) {
        m_scriptTurnedOnControl = false;
        setAiControl(false);
    }
}

void MainWindow::showScriptEditor(bool python, const QString& file)
{
    // Card 39Q: every way in (Tools menu, toolbar buttons, ScriptEditor / EditPythonScript typed or through MCP) opens the
    // window, or brings it to the front when it is open already.
    ScriptEditorWindow* w = scriptEditor();
    using Lang = ScriptEditorWindow::Language;
    if (!file.isEmpty()) {
        QString why;
        if (!w->openFile(file, &why)) say(qtr("Cannot open %1: %2", file, why));
        else if (python) w->setLanguage(Lang::Python);
    } else if (python && w->language() != Lang::Python) {
        if (w->editor()->toPlainText().trimmed().isEmpty()) w->setLanguage(Lang::Python);
        else if (!w->modified()) w->newScript(Lang::Python);
        else say(qtr("The Script Editor holds an unsaved macro: save it, or press New, before writing Python."));
    }
    w->present();
}

void MainWindow::showPlugIns(int page)
{
    // Modules: the registry's groups, done / all (not counting what macOS itself does).
    std::map<QString, std::pair<int, int>> groups;
    for (const QString& n : m_reg.commandNames()) {
        const Command* c = m_reg.commandByName(n);
        if (!c || c->status == CommandStatus::System || c->status == CommandStatus::Skip) continue;
        auto& g = groups[c->id.section(u'.', 0, 0)];
        ++g.second;
        if (c->status == CommandStatus::Done) ++g.first;
    }
    std::vector<ModuleRow> modules;
    for (const auto& [key, counts] : groups) modules.push_back({moduleName(key), key, counts.first, counts.second});
    std::sort(modules.begin(), modules.end(), [](const ModuleRow& a, const ModuleRow& b) { return a.total > b.total; });
    std::vector<LibraryRow> libraries{
        {QStringLiteral("Sophicfire"), QCoreApplication::applicationVersion()},
        {QStringLiteral("Qt"), QStringLiteral("%1 (built with %2)").arg(QString::fromLatin1(qVersion()), QStringLiteral(QT_VERSION_STR))},
        {QStringLiteral("openNURBS"), QString::number(ON::Version())},
        {QStringLiteral("OCCT"), dn::occtAvailable() ? qtr("built in") : qtr("not built in")},
        {qtr("System"), QStringLiteral("%1 (%2)").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture())},
    };
    const QString python = pythonExecutable();
    libraries.push_back({qtr("Python for scripts"), python.isEmpty() ? qtr("not found") : python});
    if (aiOrigin()) {  // card 39M2c: an AI client gets the window's page on the command line instead (77G: only an AI client)
        QStringList lines;
        if (page == PlugInsDialog::Packages) {
            lines << qtr("PackageManager: no window opened. There is no package server: Sophicfire does not download code. "
                         "Your own scripts and macros live in %1; installed plugins: -PlugInManager List.", scriptsFolder());
        } else {
            lines << qtr("PlugIns: no window opened. Sophicfire is one program: these parts are built in and always loaded "
                         "(your own plugins: -PlugInManager List).");
            for (const ModuleRow& m : modules) lines << qtr("  %1: %2 of %3 commands done", m.name, m.done, m.total);
            lines << qtr("Libraries:");
            for (const LibraryRow& l : libraries) lines << QStringLiteral("  %1: %2").arg(l.name, l.version);
        }
        say(lines.join(u'\n'));
        return;
    }
    auto* dlg = new PlugInsDialog(std::move(modules), std::move(libraries), scriptsFolder(), [this] {
        QDir().mkpath(scriptsFolder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(scriptsFolder()));
    }, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setObjectName(page == PlugInsDialog::Packages ? QStringLiteral("PackageManager") : QStringLiteral("PlugIns"));
    dlg->showPage(PlugInsDialog::Page(page));
    // Card 77G: through the control channel or a macro the window opens without holding the request (a modal exec did,
    // so it never showed); typed by a person it is modal as before.
    if (scriptDriven()) dlg->show();
    else dlg->exec();
}

QString MainWindow::supportReport() const
{
    QStringList lines;
    lines << QStringLiteral("Sophicfire %1").arg(QCoreApplication::applicationVersion());
    lines << QStringLiteral("Qt %1, openNURBS %2, OCCT %3").arg(QString::fromLatin1(qVersion())).arg(ON::Version()).arg(dn::occtAvailable() ? QStringLiteral("yes") : QStringLiteral("no"));
    lines << QStringLiteral("System: %1 (%2, %3)").arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
    lines << QStringLiteral("Model: %1 objects, %2 layers").arg(m_doc.objects().size()).arg(m_doc.layers().size());
    lines << QString() << QStringLiteral("Last command lines:");
    const QStringList all = m_history ? m_history->toPlainText().split(u'\n') : QStringList();
    for (int i = std::max(0, int(all.size()) - 50); i < all.size(); ++i) lines << all.at(i);
    return lines.join(u'\n');
}

void MainWindow::interfaceImported()
{
    // The macros panel shows the macros read; hidden toolbars and buttons, from the next start.
    if (m_macrosPanel) {
        QSettings s;
        std::vector<Macro> list;
        const int n = s.beginReadArray(QStringLiteral("macros"));
        for (int i = 0; i < n; ++i) {
            s.setArrayIndex(i);
            list.push_back({s.value(QStringLiteral("name")).toString(), s.value(QStringLiteral("text")).toString()});
        }
        s.endArray();
        m_macrosPanel->setMacros(std::move(list));
    }
    say(qtr("The interface's settings were read: toolbars and panel buttons show as saved from the next start."));
}

bool MainWindow::runScriptingCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed().toLower();
    const QString rest = unquotedArg(text.section(u' ', 1));
    if (name == u"scripteditor") {
        // Card 77G: Tools > Script > Run... ("ScriptEditor Run [file]"): a script file picked (or given) is opened in the
        // editor and run at once; Edit... (ScriptEditor alone, or with a file) only opens it.
        const QString words = text.section(u' ', 1).trimmed();
        if (words.compare(QStringLiteral("ClearOutput"), Qt::CaseInsensitive) == 0) {  // card 77G: typed, or the control channel
            scriptEditor()->clearOutput();
            return true;
        }
        if (words.section(u' ', 0, 0).compare(QStringLiteral("Run"), Qt::CaseInsensitive) == 0) {
            QString path = unquotedArg(words.section(u' ', 1));
            if (path.isEmpty() && !scriptDriven())
                path = QFileDialog::getOpenFileName(this, qtr("Run Script"), scriptsFolder(),
                                                    qtr("Scripts (*.js *.py *.txt *.macro);;All files (*)"));
            if (path.isEmpty()) {
                if (scriptDriven()) say(qtr("ScriptEditor Run: give the script's file (ScriptEditor Run /folder/script.js)."));
                return true;
            }
            if (aiOrigin() && ScriptEditorWindow::languageOfFile(path) == ScriptEditorWindow::Language::Python) {
                // Python goes through run_script (Full permission, the user asked each time), never through this line.
                say(qtr("ScriptEditor Run: an AI client runs Python with run_script (Full permission; the user is asked)."));
                return true;
            }
            ScriptEditorWindow* w = scriptEditor();
            QString why;
            if (!w->openFile(path, &why)) {
                say(qtr("Cannot open %1: %2", path, why));
                return true;
            }
            w->present();
            w->run();
            return true;
        }
        showScriptEditor(false, rest);
        return true;
    }
    if (name == u"editpythonscript") {
        showScriptEditor(true, rest);
        return true;
    }
    if (name == u"plugins") {  // PlugInManager is the Plugin Manager (batch 23, MainWindowPlugins.cpp)
        showPlugIns(PlugInsDialog::Modules);
        return true;
    }
    if (name == u"packagemanager") {
        showPlugIns(PlugInsDialog::Packages);
        return true;
    }
    if (name == u"exportruifile" || name == u"-exportruifile") {
        QString path = rest;
        if (path.isEmpty())
            path = QFileDialog::getSaveFileName(this, qtr("Export Interface"), QDir::home().filePath(QStringLiteral("Sophicfire-interface.json")),
                                                qtr("Interface settings (*.json)"));
        if (path.isEmpty()) return true;
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) path += QStringLiteral(".json");
        QString error;
        int n = 0;
        if (dn::options::exportInterface(path, &error, &n))
            say(qtr("ExportRuiFile: %1 interface settings written to %2 (OptionsImport reads them back).", n, path));
        else alert(QStringLiteral("saveFailed"), qtr("ExportRuiFile: cannot write %1: %2", path, error));
        return true;
    }
    if (name == u"support") {
        if (scriptDriven()) {  // card 39M2c: the window would wait for a person; what it offers, said instead
            say(qtr("Support: no window opened. Help on a command: CommandHelp <name> (or describe_command through MCP); "
                    "the program and the system: below (SystemInfo)."));
            runViewsWindowsCommand(QStringLiteral("SystemInfo Quiet"));
            return true;
        }
        SupportDialog dlg([this] { runViewsWindowsCommand(QStringLiteral("Help")); },
                          [this] { runViewsWindowsCommand(QStringLiteral("SystemInfo")); }, [this] { return supportReport(); }, this);
        dlg.exec();
        return true;
    }
    if (name == u"tutorials") {
        auto* dlg = new TutorialsDialog(tutorialLessons(), [this](const QString& card) {
            runViewsWindowsCommand(QStringLiteral("Help"));  // the help panel made and shown
            if (m_helpPanel) {
                m_helpPanel->showCard(card);
                showViewsWindowsPanel(m_helpPanel, false);
            }
        }, this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
        dlg->raise();
        return true;
    }
    return false;
}

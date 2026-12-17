// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CommandHistory, ReadCommandFile, SaveACopy, Rescue3dmFile's dialog, Reset and Repeat's mark (docs/commands/tools_files.md).
// The model-side work is in core/ToolsFiles (tested there); CommandHistory's window and Reset's settings work are in
// CommandHistoryWindow (tested in the panel tests).

#include "MainWindow.h"
#include "Language.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QTextCursor>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSet>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

#include "CommandHistoryWindow.h"
#include "ViewportWidget.h"
#include "core/File3dm.h"
#include "core/ToolsFiles.h"

// Card 39K-bug (docs/commands/batch39_plan.md): Save / SaveAs with the file's path after it (a command file, an MCP
// client's run_command "SaveAs /path/model.3dm"): saved there at once, no save window (an MCP client's save in a test
// instance opened the system's save window and the instance waited on it). ".3dm" is added when missing.
bool MainWindow::runSaveTyped(const QString& name, const QString& rest)
{
    QString n = name;
    while (!n.isEmpty() && (n.front() == u'-' || n.front() == u'_')) n.remove(0, 1);
    if (n.compare(QStringLiteral("Save"), Qt::CaseInsensitive) != 0 && n.compare(QStringLiteral("SaveAs"), Qt::CaseInsensitive) != 0) return false;
    QString path = rest.trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    if (!path.endsWith(QStringLiteral(".3dm"), Qt::CaseInsensitive)) path += QStringLiteral(".3dm");
    const QFileInfo fi(path);
    if (!fi.isAbsolute()) {
        m_player->refuseLine(QStringLiteral("%1: give the file's whole path (%1 /folder/model.3dm), not \"%2\"").arg(n, rest.trimmed()).toStdString());
        return true;
    }
    if (!fi.dir().exists()) {
        m_player->refuseLine(QStringLiteral("%1: there is no folder %2").arg(n, fi.dir().path()).toStdString());
        return true;
    }
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (!saveTo(fi.absoluteFilePath())) m_player->refuseLine(QStringLiteral("%1: could not write %2").arg(n, fi.absoluteFilePath()).toStdString());
    return true;
}

void MainWindow::installToolsFileHooks()
{
    m_player = std::make_unique<dn::CommandFilePlayer>(m_runner);
    m_player->onMessage([this](const std::string& line) { say(QString::fromStdString(line)); });
    m_player->setStartCommand([this](const std::string& name, const std::string& rest) {
        const QString n = QString::fromStdString(name), r = QString::fromStdString(rest);
        // Card PAUSEAI (MainWindowPausedAi.cpp): lines an AI client plays do not start a paused command (VehicleDesign,
        // PatternView and the runner's alike); the line is refused with what to do instead.
        if (const QString why = pausedForAi(n); !why.isEmpty()) {
            m_player->refuseLine(why.toStdString());
            return true;
        }
        if (n.compare(QStringLiteral("ReadCommandFile"), Qt::CaseInsensitive) == 0 || n.compare(QStringLiteral("-ReadCommandFile"), Qt::CaseInsensitive) == 0) {
            // Card CMDFIX2 (15): a line that reads a command file (an MCP client's run_command "ReadCommandFile path"
            // plays as such a line): the file's lines run next, in its place. It was skipped, so nothing ran.
            QString path = r.trimmed();
            if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
            if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
            if (path.isEmpty()) {
                m_player->refuseLine(qtr("ReadCommandFile in a line needs the file's path (ReadCommandFile /folder/model.cmds)").toStdString());
                return true;
            }
            path = commandFilePath(path);  // card 77G: a relative path is found next to the model, else in the working folder
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                m_player->refuseLine(qtr("ReadCommandFile: cannot read %1 (looked next to the model and in the working folder)").arg(path).toStdString());
                return true;
            }
            std::string why;
            if (!m_player->insertLines(dn::commandFileLines(f.readAll().toStdString()), QFileInfo(path).fileName().toStdString(), why))
                m_player->refuseLine(("ReadCommandFile: " + why).c_str());
            return true;
        }
        if (!r.isEmpty() && runSaveTyped(n, r)) return true;  // card 39K-bug: SaveAs /path/model.3dm, no save window
        if (runToolsFileCommand(r.isEmpty() ? n : n + u' ' + r)) return true;
        if (runActionsCommand(n, r)) return true;  // card 71D: NodeSet (a node's value)
        if (!r.isEmpty() && runOpenTyped(n, r)) return true;  // card N-D: -Open /path/model.3dm
        if (!r.isEmpty() && runDiagramCommand(n + u' ' + r)) return true;  // card 41B: Diagram with its options
        if (!r.isEmpty() && runDiagramViewsCommand(n + u' ' + r)) return true;  // card 51D: DiagramViews with its options
        if (!r.isEmpty() && runAnalysisCommand(n + u' ' + r)) return true;  // card 41F: Analysis Export=...
        if (!r.isEmpty() && runRecipeCommand(n + u' ' + r)) return true;  // card 45F: ExplodedAssembly Export=...
        if (!r.isEmpty() && runArchitectureToolsCommand(n + u' ' + r)) return true;  // card 45H: ArchitectureTools Open=...
        if (!r.isEmpty() && runImageTo3DCommand(n + u' ' + r)) return true;  // card I3D: ImageTo3D List, Import=... Height=...
        if (!r.isEmpty() && runRenderWindowCommand(n + u' ' + r)) return true;  // card THREE-RENDER: RenderWindow with options typed
        if (!r.isEmpty() && runStyleSheetCommand(n + u' ' + r)) return true;  // card 49F: ArchStyleSheet Styles=... Export=...
        if (runFormStyleCommand(r.isEmpty() ? n : n + u' ' + r)) return true;  // card 61D: FormStyle alone (the window), FormStyle Sheet=...
        if (r.isEmpty() && runJewelryStyleCommand(n)) return true;  // card 66A: JewelryStyle alone (the Jewelry window)
        if (r.isEmpty() && runVehicleDesignCommand(n)) return true;  // card 67E: VehicleDesign (the Vehicle window)
        if (!r.isEmpty() && runNodeUiCommand(n + u' ' + r)) return true;  // card 72A: NodeUI <path>, ToolPanel <tool>
        // Card 77G: a window command's typed form, as the command line takes it (NamedPosition Save Start, WindowLayout
        // <name>, ShowToolbar <name> Show, Print PDF=..., Rename <name>, OptionsExport <path>, -PlugInManager List ...):
        // the same handlers, in the same order, as MainWindow::runTypedCommand; it was refused here as "takes no options".
        if (!r.isEmpty() && !dn::createCommand(name) && runWindowCommandWithWords(n + u' ' + r)) return true;
        // Card 37D: a window command with words (ZoomExtents All): its one option, else the words refused by name.
        if (!r.isEmpty() && !dn::createCommand(name))
            if (const Command* c = m_reg.commandByName(n); c && (c->status == CommandStatus::Done || c->status == CommandStatus::Partial)) {
                const QString words = r.simplified();
                const bool zoom = c->id == u"view.zoom_extents";
                if (zoom && (words.compare(QStringLiteral("All"), Qt::CaseInsensitive) == 0 || words.compare(QStringLiteral("All=Yes"), Qt::CaseInsensitive) == 0)) {
                    runAction(QStringLiteral("view.zoom.zoom_extents_all"));
                    return true;
                }
                m_player->refuseLine(QStringLiteral("%1 does not know the option \"%2\"%3")
                                         .arg(n, words, zoom ? QStringLiteral(" (its one option: All, every view)") : QStringLiteral(" (it takes no options)"))
                                         .toStdString());
                return true;
            }
        if (!r.isEmpty()) return false;  // a runner command given its words one by one
        if (runPanelCommand(n) || runFileCommand(n) || runClipboardCommand(n)) return true;
        // 修正 2026-11-19 (an AI through MCP: ZoomExtents was "no command"): a command the window carries out itself
        // (views and the like, not the runner's), run by its registry id as when typed on the command line.
        if (!dn::createCommand(name))
            if (const Command* c = m_reg.commandByName(n); c && (c->status == CommandStatus::Done || c->status == CommandStatus::Partial)) {
                runAction(c->id);
                return true;
            }
        return false;
    });
    m_runner.onCancelled([this](const std::string& name) {
        toolsFileCommandEnded(false);
        undoEditCommandEnded(name);  // card undo_edit_more: SetRedrawOff comes back on
    });

    // Repeat's mark in the status bar: shown while it is on; a click turns it off.
    m_repeatBadge = new QToolButton;
    m_repeatBadge->setObjectName(QStringLiteral("repeatBadge"));
    m_repeatBadge->setText(QStringLiteral("Repeat"));
    m_repeatBadge->setAutoRaise(true);
    m_repeatBadge->setCheckable(true);
    m_repeatBadge->setChecked(true);
    m_repeatBadge->setStyleSheet(QStringLiteral("QToolButton { font-weight: bold; color: #1E9E5A; }"));
    m_repeatBadge->setToolTip(qtr("Repeat: the command starts again when it ends (Esc ends this round; click here to turn it off)"));
    m_repeatBadge->setVisible(false);
    connect(m_repeatBadge, &QToolButton::clicked, this, [this] {
        m_runner.setAutoRepeat(false);
        say(qtr("Repeat off."));
        updateRepeatBadge();
    });
    statusBar()->addWidget(m_repeatBadge);
}

QString MainWindow::commandFilePath(const QString& typed) const
{
    // Card 77G: ReadCommandFile's path: whole, ~/..., or relative to the model's folder, then to the working folder (as
    // a person types "examples/box.txt"); a name that is found nowhere comes back as given (the caller says so).
    QString path = typed;
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    if (QFileInfo(path).isAbsolute()) return path;
    if (!m_path.isEmpty()) {
        const QString near = QFileInfo(m_path).dir().filePath(path);
        if (QFileInfo(near).isFile()) return QFileInfo(near).absoluteFilePath();
    }
    const QString here = QDir::current().filePath(path);
    if (QFileInfo(here).isFile()) return QFileInfo(here).absoluteFilePath();
    return path;
}

bool MainWindow::runWindowCommandWithWords(const QString& text)
{
    // Only the window commands whose typed form reads its words; the others still refuse them by name (card 37D).
    static const QSet<QString> kTakeWords{
        // settings (MainWindowSettings.cpp)
        QStringLiteral("documentproperties"), QStringLiteral("options"), QStringLiteral("optionsexport"), QStringLiteral("optionsimport"),
        // named lists and layouts (MainWindowNamedPanels.cpp)
        QStringLiteral("namedselections"), QStringLiteral("namedposition"), QStringLiteral("namedpositions"), QStringLiteral("snapshots"),
        QStringLiteral("savewindowlayout"), QStringLiteral("windowlayout"), QStringLiteral("showobjectsnapsundercursor"),
        // views and windows (MainWindowViewsWindows.cpp)
        QStringLiteral("newfloatingviewport"), QStringLiteral("exportbitmaps"), QStringLiteral("zoom1to1calibrate"), QStringLiteral("commands"),
        QStringLiteral("commandhelp"), QStringLiteral("help"), QStringLiteral("systeminfo"), QStringLiteral("toolbar"), QStringLiteral("showtoolbar"),
        QStringLiteral("containers"),
        // scripting and plugins (MainWindowScripting.cpp, MainWindowPlugins.cpp)
        QStringLiteral("scripteditor"), QStringLiteral("editpythonscript"), QStringLiteral("exportruifile"), QStringLiteral("pluginmanager"),
        // files (MainWindowFilesPrint.cpp)
        QStringLiteral("rename"), QStringLiteral("moveto"), QStringLiteral("saveastemplate"), QStringLiteral("newusingtemplate"),
        QStringLiteral("printdisplay"), QStringLiteral("print"),
        // card 77N: MainWindowAssets.cpp
        QStringLiteral("saveasasset")};
    QString name = text.section(u' ', 0, 0).trimmed().toLower();
    while (!name.isEmpty() && (name.front() == u'-' || name.front() == u'_')) name.remove(0, 1);
    if (!kTakeWords.contains(name)) return false;
    return runSettingsCommand(text) || runNamedPanelCommand(text) || runViewsWindowsCommand(text) || runScriptingCommand(text) ||
           runPluginsCommand(text) || runFileCommand(text) || runAssetsCommand(text);
}

void MainWindow::updateRepeatBadge()
{
    if (m_repeatBadge) m_repeatBadge->setVisible(m_runner.autoRepeat());
}

void MainWindow::toolsFileCommandEnded(bool finished)
{
    if (m_player) m_player->commandEnded(finished);
}

void MainWindow::addHistoryLine(const QString& line)
{
    m_historyLines.append(line.split(QLatin1Char('\n')));
    if (m_historyWindow) m_historyWindow->appendLine(qtrShownLines(line));  // card 77G: shown translated, kept as said
}

bool MainWindow::runToolsFileCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed().toLower();
    QString rest = text.section(u' ', 1).trimmed();
    if (rest.size() > 1 && rest.startsWith(u'"') && rest.endsWith(u'"')) rest = rest.mid(1, rest.size() - 2);

    if (name == u"commandhistory") {
        if (!m_historyWindow) {
            m_historyWindow = new CommandHistoryWindow(this);
            m_historyWindow->setSaveHandler([this] { saveCommandHistory(QString()); });
            actionsWindowMade();  // card 71D: the "All actions" page
        }
        QStringList shown = m_historyLines;  // card 77G
        for (QString& l : shown) l = qtrShownLines(l);
        m_historyWindow->setLines(shown);
        if (rest.compare(QStringLiteral("Actions"), Qt::CaseInsensitive) == 0) m_historyWindow->showActions();  // card 71D
        if (rest.compare(QStringLiteral("Save"), Qt::CaseInsensitive) == 0) {  // CommandHistory, Save: straight to a file
            saveCommandHistory(QString());
            return true;
        }
        m_historyWindow->show();
        m_historyWindow->raise();
        m_historyWindow->activateWindow();
        return true;
    }
    if (name == u"savecommandhistory" || (name == u"-commandhistory" && !rest.isEmpty())) {
        saveCommandHistory(rest);
        return true;
    }
    if (name == u"readcommandfile" || name == u"-readcommandfile") {
        const bool ai = aiOrigin();  // card PAUSEAI: an AI client's file plays as its lines
        if (m_player && m_player->playing()) m_player->stop(qtr("stopped: another file started").toStdString());
        QString path = rest;
        if (path.isEmpty())
            path = QFileDialog::getOpenFileName(this, qtr("Read Command File"), QFileInfo(m_path).path(),
                                                qtr("Command files (*.txt);;All files (*)"));
        if (path.isEmpty()) return true;
        path = commandFilePath(path);  // card 77G
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            say(qtr("ReadCommandFile: cannot read %1", path));
            return true;
        }
        const std::string content = f.readAll().toStdString();
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_aiLines = ai;
        m_player->play(dn::commandFileLines(content), QFileInfo(path).fileName().toStdString());
        m_prompt->setFocus();
        return true;
    }
    if (name == u"saveacopy" || name == u"-saveacopy") {
        QString path = rest;
        if (path.isEmpty()) {
            const QString base = m_path.isEmpty() ? QStringLiteral("Untitled copy.3dm")
                                                  : QFileInfo(m_path).dir().filePath(QFileInfo(m_path).completeBaseName() +
                                                                                     QStringLiteral(" copy.3dm"));
            path = QFileDialog::getSaveFileName(this, qtr("Save a Copy"), base, qtr("3DM Models (*.3dm)"));
            if (path.isEmpty()) return true;
        }
        if (!path.endsWith(QStringLiteral(".3dm"), Qt::CaseInsensitive)) path += QStringLiteral(".3dm");
        {
            std::vector<ON_3dmView> views;  // the viewports' views go with it, as Save writes them
            for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
            m_doc.setViewportViews(std::move(views));
        }
        std::string report;
        dn::saveACopy(m_doc, path.toStdString(), report);
        say(QString::fromStdString(report));  // the window's file name and unsaved state stay as they are
        return true;
    }
    if (name == u"rescue3dmfile" && rest.isEmpty()) {
        const QString path = QFileDialog::getOpenFileName(this, qtr("Rescue 3dm File"), QFileInfo(m_path).path(),
                                                          qtr("3DM Models (*.3dm);;All files (*)"));
        if (path.isEmpty()) return true;
        m_runner.start("Rescue3dmFile", "\"" + path.toStdString() + "\"");
        m_prompt->setFocus();
        return true;
    }
    if (name == u"reset") {
        if (scriptDriven()) {
            // Card 39M2c: an AI client or a script: the question is asked in a window that does not hold the call; the
            // person answers it (Reset or Cancel), and the call says so at once.
            auto* box = new QMessageBox(QMessageBox::Question, qtr("Reset"), resetExplanation(), QMessageBox::Reset | QMessageBox::Cancel, this);
            box->setDefaultButton(QMessageBox::Cancel);
            box->setObjectName(QStringLiteral("Reset"));  // found by its name (the system shows no title on a question)
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::NonModal);
            connect(box, &QMessageBox::finished, this, [this, box](int) {
                if (box->standardButton(box->clickedButton()) == QMessageBox::Reset) QTimer::singleShot(0, this, [this] { resetAndReopen(); });
                else say(qtr("Reset: cancelled, nothing changed."));
            });
            box->show();
            say(qtr("Reset: asked in the \"Reset\" window, which waits for the user's answer (Reset puts every setting back to its "
                    "default and opens the window again; Cancel changes nothing). Nothing is changed until then."));
            return true;
        }
        const auto answer = QMessageBox::question(this, qtr("Reset"), resetExplanation(),
                                                  QMessageBox::Reset | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Reset) {
            say(qtr("Reset: cancelled, nothing changed."));
            return true;
        }
        // After the question's window has gone (and any control request about it is answered).
        QTimer::singleShot(0, this, [this] { resetAndReopen(); });
        return true;
    }
    return false;
}

void MainWindow::saveCommandHistory(QString path)
{
    if (!m_historyWindow) {
        m_historyWindow = new CommandHistoryWindow(this);
        m_historyWindow->setSaveHandler([this] { saveCommandHistory(QString()); });
        actionsWindowMade();  // card 71D
    }
    m_historyWindow->setLines(m_historyLines);
    if (path.isEmpty())
        path = QFileDialog::getSaveFileName(this, qtr("Save Command History"),
                                            QDir(QFileInfo(m_path).path()).filePath(QStringLiteral("Command History.txt")),  // i18n: not shown
                                            qtr("Text (*.txt)"));
    if (path.isEmpty()) return;
    if (m_historyWindow->saveTo(path)) say(qtr("CommandHistory: saved %1 lines to %2").arg(m_historyLines.size()).arg(path));
    else say(qtr("CommandHistory: cannot write %1", path));
}

void MainWindow::resetAndReopen()
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (m_player) m_player->stop();
    QSettings settings;
    const int n = resetSettings(settings);
    // The model goes to the new window through a file of its own (objects, layers, views and the rest as Save keeps them).
    const QString temp = QDir(QDir::tempPath()).filePath(QStringLiteral("dnurbs-reset-%1.3dm").arg(quintptr(this)));
    {
        std::vector<ON_3dmView> views;
        for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
        m_doc.setViewportViews(std::move(views));
    }
    std::string error;
    if (!dn::write3dm(m_doc, temp.toStdString(), &error)) {
        say(qtr("Reset: the settings are back to their defaults (%1 removed); the window could not be opened "
                           "again (%2), so it shows them from the next launch.")
                .arg(n)
                .arg(QString::fromStdString(error)));
        return;
    }
    const bool ai = aiControl();
    const QString socket = m_controlPath;
    if (ai) setAiControl(false);  // the channel moves to the new window

    auto* w = new MainWindow(m_reg);
    if (testAttribute(Qt::WA_DontShowOnScreen)) w->setAttribute(Qt::WA_DontShowOnScreen);
    w->m_loading = true;
    std::string readError;
    dn::read3dm(w->m_doc, temp.toStdString(), &readError);
    w->m_loading = false;
    w->flushLoadRefresh();
    w->restoreViewportCameras();
    QFile::remove(temp);
    w->m_untitledNumber = m_untitledNumber;
    w->setCurrentFile(m_path);
    w->setWindowModified(isWindowModified());
    w->m_historyLines = m_historyLines;
    w->m_history->setPlainText(m_history->toPlainText());
    w->m_history->moveCursor(QTextCursor::End);
    w->show();
    w->raise();
    w->activateWindow();
    w->say(qtr("Reset: %1 settings put back to their defaults; the window opened again with them (%2 objects, "
                          "unchanged).")
               .arg(n)
               .arg(w->m_doc.objects().size()));
    if (ai) {
        w->setControlSocketPath(socket);
        w->setAiControl(true);
    }
    m_resetClosing = true;
    setWindowModified(false);  // carried over: closing this one asks nothing
    close();
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60D (docs/commands/batch60_ai_reliability.md "60D 无窗口运行"): a Sophicfire with no window on screen and nobody at
// it (`--headless`, and `--mcp --headless`, which starts one for its AI client). Everything goes through the same window
// and command engine as usual, only never shown; what needs a person at the window is answered here:
// - the requests about the window itself (the user's markups, the render panel, the window's buttons) say there is no window;
// - a question for the user (save this file? run this script?) is not asked: a file is written only in the folders the
//   headless Sophicfire was started with (--files, the --open file, its recovery folder), anything else is refused;
// - quitting (the `quit` request, the bridge gone, a terminate signal) asks nothing: unsaved changes go to a recovery file
//   whose path the answer and the log say.
#include "MainWindow.h"
#include "core/FullPath.h"

#include <QApplication>
#include <QEvent>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <cstdio>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "core/File3dm.h"
#include "ProgramOptions.h"
#include "ViewportWidget.h"

namespace {

bool g_headless = false;
QString g_kept;  // the recovery file the quit request wrote (said again in the log)
#ifndef Q_OS_WIN
int g_signalPipe[2] = {-1, -1};
#endif

#ifndef Q_OS_WIN
void onQuitSignal(int)
{
    const char c = 1;
    if (g_signalPipe[1] >= 0) {
        const ssize_t n = ::write(g_signalPipe[1], &c, 1);
        (void)n;
    }
}
#endif

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }

// A path as the file system has it (/tmp and /private/tmp the same), for a file that need not be there yet.
QString canonicalPath(const QString& path)
{
    const QFileInfo fi(QDir::cleanPath(path));
    if (fi.exists()) return fi.canonicalFilePath();
    const QString dir = QFileInfo(fi.absolutePath()).canonicalFilePath();
    return dir.isEmpty() ? fi.absoluteFilePath() : dir + QLatin1Char('/') + fi.fileName();
}

// Every window a headless Sophicfire opens (a command's settings, a question) is kept off the screen like the main one:
// set as it is shown, before it reaches the screen (a widget's show event comes before its window is put up).
class OffScreen : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show)
            if (auto* w = qobject_cast<QWidget*>(watched); w && w->isWindow() && !w->testAttribute(Qt::WA_DontShowOnScreen))
                w->setAttribute(Qt::WA_DontShowOnScreen);
        return false;
    }
};

const char* const kNoWindow = "not available without a window: this Sophicfire runs headless (--headless), with nobody at it";

}  // namespace

bool MainWindow::headless() { return g_headless; }

void MainWindow::setHeadless(const HeadlessSetup& setup)
{
    g_headless = true;
    m_headlessSetup = setup;
    setAttribute(Qt::WA_DontShowOnScreen);
    qApp->installEventFilter(new OffScreen(qApp));
    if (m_headlessSetup.recoveryDir.isEmpty()) m_headlessSetup.recoveryDir = QDir::temp().filePath(QStringLiteral("sophicfire-headless"));
    // A terminate, interrupt or hang-up signal: the changes kept, then quit (read through a pipe, in the event loop).
    // (Windows has no such signal for a program without a console: there the quit request and parentPid below.)
#ifndef Q_OS_WIN
    if (g_signalPipe[0] < 0 && ::pipe(g_signalPipe) == 0) {
        auto* n = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, this);
        connect(n, &QSocketNotifier::activated, this, [this] {
            char c;
            const ssize_t got = ::read(g_signalPipe[0], &c, 1);
            (void)got;
            headlessQuit(QStringLiteral("a signal to quit"));
        });
        std::signal(SIGTERM, onQuitSignal);
        std::signal(SIGINT, onQuitSignal);
        std::signal(SIGHUP, onQuitSignal);
    }
#endif
    // Started by `--mcp --headless`: the bridge gone (its AI client closed it, or it was killed) ends this one too.
    if (setup.parentPid > 0) {
        auto* t = new QTimer(this);
        const qint64 parent = setup.parentPid;
        connect(t, &QTimer::timeout, this, [this, parent] {
#ifdef Q_OS_WIN
            if (!dn::options::processRunning(parent))
#else
            if (qint64(::getppid()) != parent || (::kill(pid_t(parent), 0) != 0 && errno == ESRCH))
#endif
                headlessQuit(QStringLiteral("the MCP bridge that started it is gone"));
        });
        t->start(1000);
    }
    std::fprintf(stderr, "sophicfire-headless: ready (pid %lld); unsaved changes on quit go to %s\n", qint64(QCoreApplication::applicationPid()),
                 qPrintable(headlessRecoveryPath()));
    std::fflush(stderr);
}

QString MainWindow::headlessRecoveryPath() const
{
    QString base = QFileInfo(windowTitle().remove(QStringLiteral("[*]"))).completeBaseName();
    if (base.isEmpty()) base = QStringLiteral("Untitled");
    base.replace(QRegularExpression(QStringLiteral("[^\\w\\- ]")), QStringLiteral("_"));
    return QDir(m_headlessSetup.recoveryDir).filePath(QStringLiteral("%1-recovered-%2.3dm").arg(base).arg(QCoreApplication::applicationPid()));
}

QString MainWindow::headlessKeepChanges()
{
    if (!isWindowModified()) return {};
    const QString path = headlessRecoveryPath();
    QDir().mkpath(QFileInfo(path).path());
    {
        std::vector<ON_3dmView> views;  // the viewports' views go with it, as Save writes them
        for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
        m_doc.setViewportViews(std::move(views));
    }
    std::string error;
    if (!dn::write3dm(m_doc, path.toStdString(), &error)) {
        std::fprintf(stderr, "sophicfire-headless: cannot write the recovery file %s: %s\n", qPrintable(path), error.c_str());
        return {};
    }
    return path;
}

void MainWindow::headlessQuit(const QString& why)
{
    static bool quitting = false;
    if (quitting) return;
    quitting = true;
    QString kept = headlessKeepChanges();
    if (kept.isEmpty()) kept = g_kept;
    std::fprintf(stderr, "sophicfire-headless: quit (%s): %s\n", qPrintable(why),
                 kept.isEmpty() ? "nothing unsaved" : qPrintable(QStringLiteral("unsaved changes kept in ") + kept));
    std::fflush(stderr);
    setWindowModified(false);
    finishAutosave();
    setAiControl(false);  // its socket file removed
    QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(0); });
}

std::optional<QJsonObject> MainWindow::headlessRefusal(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"quit") {
        // Asked by `--mcp --headless` when its client is done (or by a test): answered first, then quit.
        const QString kept = headlessKeepChanges();
        g_kept = kept;
        setWindowModified(false);
        QTimer::singleShot(100, this, [this] { headlessQuit(QStringLiteral("asked to")); });
        return QJsonObject{{"ok", true},
                           {"recovery", kept},
                           {"note", kept.isEmpty() ? QStringLiteral("Nothing unsaved; quitting.")
                                                   : QStringLiteral("Unsaved changes kept in %1 (open it to go on); quitting.").arg(kept)}};
    }
    // What only a window with a person at it has: their marked-up problems, the render panel's request, the window's own
    // buttons and windows, a whole-window picture.
    if (cmd == u"markup" || cmd == u"render_request" || cmd == u"ui" || cmd == u"windows")
        return fail(QStringLiteral("%1 is %2 (it has no markups, render panel or buttons to read). Model, look with screenshot view=..., "
                                   "and save with save_as.").arg(cmd, QLatin1String(kNoWindow)));
    if (cmd == u"screenshot" && req.contains(QStringLiteral("window")))
        return fail(QStringLiteral("A picture of a window is %1: screenshot view=Perspective (or Top, Front ...) shoots a viewport.").arg(QLatin1String(kNoWindow)));
    if ((cmd == u"schedule" || cmd == u"storyboard") && req.value(QStringLiteral("show")).toBool())
        return fail(QStringLiteral("show= (a panel on screen) is %1; ask without show.").arg(QLatin1String(kNoWindow)));
    return std::nullopt;
}

bool MainWindow::headlessAllows(const QString& said, const QString& detail)
{
    // The paths the question is about: the save_as path (detail), and any absolute path in the command line.
    QStringList paths;
    if (QDir::isAbsolutePath(detail.trimmed()) && !detail.contains(QLatin1Char('\n'))) paths << detail.trimmed();
    // A path in quotes is taken whole, spaces and all; the one in detail is not read a second time, cut at its spaces.
    QString rest = said;
    for (const QString& p : paths) rest.remove(p);
    const QStringList pieces = rest.split(QLatin1Char('"'));
    for (int i = 0; i < pieces.size(); ++i)
        for (QString word : i % 2 ? QStringList{pieces[i]} : pieces[i].split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (!dn::isFullPath(word.toStdString())) word = word.mid(word.indexOf(QLatin1Char('=')) + 1);  // Folder=/a/b
            if (dn::isFullPath(word.toStdString()) && !paths.contains(word)) paths << word;
        }
    QStringList allowed = m_headlessSetup.files;
    allowed << m_headlessSetup.recoveryDir;
    bool ok = !paths.isEmpty();
    for (const QString& p : paths) {
        const QString c = canonicalPath(p);
        bool in = false;
        for (const QString& a : allowed) {
            const QString ca = canonicalPath(a);
            if (c == ca || (QFileInfo(ca).isDir() && c.startsWith(ca + QLatin1Char('/')))) in = true;
        }
        ok = ok && in;
    }
    m_headlessRefused = !ok;
    say(ok ? QStringLiteral("[AI] headless: allowed (in a --files folder): %1").arg(said)
           : QStringLiteral("[AI] headless: not allowed (nobody to ask, not in a --files folder): %1").arg(said));
    return ok;
}

QString MainWindow::headlessRefusedText() const
{
    QStringList allowed = m_headlessSetup.files;
    allowed << m_headlessSetup.recoveryDir;
    return QStringLiteral("This Sophicfire runs headless (--headless): nobody is at it to allow this, so it was not done. It writes files "
                          "without asking only in the folders it was started with (--files, the --open file, its recovery folder): %1. "
                          "Use save_as path= there, or start it with --files <folder>.")
        .arg(allowed.join(QStringLiteral(", ")));
}

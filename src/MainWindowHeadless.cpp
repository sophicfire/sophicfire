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
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QTimer>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "core/File3dm.h"
#include "core/ImportedMaterials.h"
#include "core/Interrupt.h"
#include "core/UsdImport.h"
#include "ProgramOptions.h"
#include "ViewportWidget.h"

namespace {

bool g_headless = false;
QString g_kept;  // the recovery file the quit request wrote (said again in the log)
#ifndef Q_OS_WIN
int g_signalPipe[2] = {-1, -1};
#endif

std::atomic<bool> g_quitAsked{false};  // a quit signal was taken, or the quit request answered
std::atomic<bool> g_quitting{false};   // the orderly quit is under way (keeping the changes may take a while)
std::atomic<int> g_working{0};         // requests being answered now (one inside another while a command shows progress)

// 2026-12-25: at this share of its memory limit a headless Sophicfire asks the work under way to stop (dn::askMemoryStop),
// so that the limit itself, which ends the process, is met only by work that cannot be stopped.
constexpr double kMemoryStopShare = 0.85;

// 2026-12-23: what the event loop cannot do while a command keeps it busy. The quit signal, the quit request and the look
// at whether the bridge is still there all wait for the loop to turn, so a command that does not end kept a headless
// Sophicfire running at full CPU with nobody left to stop it, and one that ate memory took the machine with it (129 GB
// on a 24 GB machine: its swap full, every program crawling). This thread looks once a second:
// - asked to quit, or its bridge gone, and still running 20 s later: the process ends here (exit code 3). What was not
//   saved is lost; the loop would have kept it in the recovery file, had it turned.
// - more memory in use than a headless Sophicfire may (dn::headlessMemoryLimitMB): the process ends (exit code 4). The
//   bridge tells its AI client why and starts a new one, with the copy of the model this one kept (headlessCheckpoint).
// - 2026-12-25: at 85% of that limit, with a request under way: the work is asked to stop (dn::askMemoryStop). A command
//   that shows its progress, and work under an interrupt scope, stop at their next step and the model stays; the
//   answer says why (headlessRequestEnded).
void watchHeadless(qint64 parent)
{
    const double limitMB = dn::headlessMemoryLimitMB();
    std::thread([parent, limitMB] {
        int alone = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            bool left = g_quitAsked.load();
            if (!left && parent > 0) {
#ifdef Q_OS_WIN
                left = !dn::options::processRunning(parent);
#else
                left = qint64(::getppid()) != parent || (::kill(pid_t(parent), 0) != 0 && errno == ESRCH);
#endif
            }
            alone = left && !g_quitting.load() ? alone + 1 : 0;
            if (alone >= 20) {
                std::fprintf(stderr, "sophicfire-headless: asked to quit (or its MCP bridge is gone) and the command under way did not end in 20 s: "
                                     "stopped; unsaved changes are lost\n");
                std::fflush(stderr);
                std::_Exit(3);
            }
            if (limitMB > 0) {
                const double used = dn::processMemoryMB();
                if (used > kMemoryStopShare * limitMB && used <= limitMB && g_working.load() > 0 && !dn::memoryStopAsked()) {
                    dn::askMemoryStop(used);
                    std::fprintf(stderr, "sophicfire-headless: %.0f MB of memory in use, near the %.0f MB a headless Sophicfire may use: "
                                         "the work under way is asked to stop\n", used, limitMB);
                    std::fflush(stderr);
                }
                if (used > limitMB) {
                    std::fprintf(stderr, "sophicfire-headless: %.0f MB of memory in use, more than a headless Sophicfire may (%.0f MB; "
                                         "DNURBS_HEADLESS_MEMORY_MB sets another limit, 0 none): stopped; unsaved changes are lost\n",
                                 used, limitMB);
                    std::fflush(stderr);
                    std::_Exit(4);
                }
            }
        }
    }).detach();
}

#ifndef Q_OS_WIN
void onQuitSignal(int)
{
    g_quitAsked.store(true);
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
    // Card USD-IN: a USD file refers to other files (references, payloads, sublayers). Started with --files, those are
    // read only in the folders Import itself is kept to (headlessAllows, reading), never elsewhere on the machine.
    if (m_headlessSetup.filesGiven) {
        std::vector<std::string> folders;
        for (const QString& f : m_headlessSetup.files + m_headlessSetup.readFiles) folders.push_back(f.toStdString());
        folders.push_back(m_headlessSetup.recoveryDir.toStdString());
        dn::setUsdReadFolders(folders);
        // Card UVMAT, batch 3: images inside an imported file are kept as files; only in the folders writing is kept to.
        std::vector<std::string> writable;
        for (const QString& f : m_headlessSetup.files) writable.push_back(f.toStdString());
        writable.push_back(m_headlessSetup.recoveryDir.toStdString());
        dn::setImportedImageFolders(writable);
    }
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
    {
        // 2026-12-25: the copy kept as it goes (headlessCheckpoint), looked at every 2 s while nothing is being done.
        // Copies left by headless Sophicfires that ended unasked with nobody to start them again (their bridge gone
        // too) stay in the recovery folder for a week, then go: only files named checkpoint-<pid>.*, only there.
        const QDir folder(m_headlessSetup.recoveryDir);
        const QDateTime old = QDateTime::currentDateTime().addDays(-7);
        for (const QFileInfo& f : folder.entryInfoList({QStringLiteral("checkpoint-*.json"), QStringLiteral("checkpoint-*.3dm"), QStringLiteral("checkpoint-*.3dm.part")}, QDir::Files))
            if (f.lastModified() < old) QFile::remove(f.absoluteFilePath());
        auto* t = new QTimer(this);
        connect(t, &QTimer::timeout, this, &MainWindow::headlessCheckpoint);
        t->start(2000);
    }
    watchHeadless(setup.parentPid);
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

// ---- 2026-12-25: the copy kept as it goes ---------------------------------------------------------------------------
// A headless Sophicfire that was stopped for its memory, or crashed, took the model with it: what was not saved was
// lost, and the AI client was told to build it again. Now a copy of the model is written into the recovery folder
// whenever the model has changed and nothing is being done (no request under way, no command waiting): at most every 5
// s, and no oftener than ten times the time the last copy took to write, so that keeping it costs a tenth of the time at
// the most. Beside it a small file says what it is (the model's own file, the revision, the objects, when); a model
// with no unsaved changes has only that file, naming the saved file itself. The bridge reads it when this Sophicfire
// ends unasked, and starts the next one with the copy (--recover) or the saved file (--open). An orderly quit removes both.
QString MainWindow::headlessCheckpointInfoPath() const
{
    return QDir(m_headlessSetup.recoveryDir).filePath(QStringLiteral("checkpoint-%1.json").arg(QCoreApplication::applicationPid()));
}

void MainWindow::headlessCheckpoint()
{
    if (!headless() || m_loading || g_quitting.load() || g_quitAsked.load() || g_working.load() > 0 || m_runner.active() || m_inProgressEvents > 0) return;
    const qint64 revision = qint64(m_doc.revision());
    if (revision == m_checkpointRevision) return;
    if (m_checkpointClock.isValid() && m_checkpointClock.elapsed() < std::max<qint64>(5000, 10 * m_checkpointTookMs)) return;
    const QString info = headlessCheckpointInfoPath();
    QString copy = info.left(info.size() - 5) + QStringLiteral(".3dm");
    if (!isWindowModified() && m_path.isEmpty()) {  // a new model nothing was done to: nothing to keep
        QFile::remove(info);
        QFile::remove(copy);
        m_checkpointRevision = revision;
        return;
    }
    QDir().mkpath(QFileInfo(info).path());
    QElapsedTimer took;
    took.start();
    const bool unsaved = isWindowModified();
    if (unsaved) {
        {
            std::vector<ON_3dmView> views;  // the viewports' views go with it, as Save writes them
            for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
            m_doc.setViewportViews(std::move(views));
        }
        // Written beside and then put in place, so that a stop in the middle leaves the copy before it whole.
        const QString part = copy + QStringLiteral(".part");
        std::string error;
        if (!dn::write3dm(m_doc, part.toStdString(), &error)) {
            std::fprintf(stderr, "sophicfire-headless: cannot keep a copy of the model in %s: %s\n", qPrintable(part), error.c_str());
            QFile::remove(part);
            m_checkpointClock.start();
            return;
        }
        QFile::remove(copy);
        if (!QFile::rename(part, copy)) return;
    } else {
        QFile::remove(copy);
        copy = m_path;  // nothing unsaved: the model's own file is the copy
    }
    QSaveFile f(info);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"file", copy},
                                          {"original", m_path},
                                          {"saved_file", !unsaved},
                                          {"revision", revision},
                                          {"objects", int(m_doc.objects().size())},
                                          {"wrote_ms", took.elapsed()},
                                          {"at", QDateTime::currentMSecsSinceEpoch()}})
                    .toJson(QJsonDocument::Compact));
        f.commit();
    }
    m_checkpointRevision = revision;
    m_checkpointTookMs = took.elapsed();
    m_checkpointClock.start();
    if (!m_recoveredFrom.isEmpty()) {  // the copy this one was started from is no longer the newest
        QFile::remove(m_recoveredFrom);
        QFile::remove(m_recoveredFrom.left(m_recoveredFrom.size() - 4) + QStringLiteral(".json"));
        m_recoveredFrom.clear();
    }
}

bool MainWindow::headlessRecover(const QString& file, const QString& as)
{
    if (!openFile(file)) return false;
    setCurrentFile(as);  // goes on as the model's own file (Save writes there), with unsaved changes
    setWindowModified(true);
    m_recoveredFrom = file;
    std::fprintf(stderr, "sophicfire-headless: the model opened again from the copy %s\n", qPrintable(file));
    std::fflush(stderr);
    return true;
}

void MainWindow::headlessRequestBegan() { g_working.fetch_add(1); }

void MainWindow::headlessRequestEnded(QJsonObject& answer)
{
    if (g_working.fetch_sub(1) > 1) return;  // a request answered inside another's progress: the outer one says it
    const double used = dn::memoryStopUsedMB();
    if (used <= 0) return;
    dn::clearMemoryStop();
    dn::releaseFreeMemory();
    const double limit = dn::headlessMemoryLimitMB(), now = dn::processMemoryMB();
    // i18n: as is (for the AI client)
    answer["memory_note"] =
        QStringLiteral("Memory: this call was using %1 GB, near the %2 GB a headless Sophicfire may use (DNURBS_HEADLESS_MEMORY_MB sets another limit), so "
                       "the work under way was asked to stop before that limit ended the program and the model with it. A command that shows its "
                       "progress stops at its next step and leaves the model as it was (the answer above says what it came to). The model is kept; "
                       "%3 GB are in use now. Do it in smaller steps: fewer copies at once, coarser meshes, lower subdivision, fewer quads.")
            .arg(used / 1024.0, 0, 'f', 1)
            .arg(limit / 1024.0, 0, 'f', 1)
            .arg(now / 1024.0, 0, 'f', 1);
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
    g_quitting.store(true);
    QString kept = headlessKeepChanges();
    if (kept.isEmpty()) kept = g_kept;
    std::fprintf(stderr, "sophicfire-headless: quit (%s): %s\n", qPrintable(why),
                 kept.isEmpty() ? "nothing unsaved" : qPrintable(QStringLiteral("unsaved changes kept in ") + kept));
    std::fflush(stderr);
    setWindowModified(false);
    finishAutosave();
    {  // 2026-12-25: an orderly quit: the copy kept as it went is not needed (unsaved changes are in the recovery file)
        const QString info = headlessCheckpointInfoPath();
        QFile::remove(info);
        QFile::remove(info.left(info.size() - 5) + QStringLiteral(".3dm"));
        QFile::remove(info.left(info.size() - 5) + QStringLiteral(".3dm.part"));
    }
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
        g_quitAsked.store(true);
        QTimer::singleShot(100, this, [this] { headlessQuit(QStringLiteral("asked to")); });
        return QJsonObject{{"ok", true},
                           {"recovery", kept},
                           {"note", kept.isEmpty() ? QStringLiteral("Nothing unsaved; quitting.")
                                                   : QStringLiteral("Unsaved changes kept in %1 (open it to go on); quitting.").arg(kept)}};
    }
    // For tests/mcp/test_mcp_headless_watch.py only (DNURBS_TEST_HOOKS set): this request keeps the event loop busy for
    // `ms` and holds `mb` MB meanwhile, as a command that does not end or eats memory would.
    if (cmd == u"test_busy" && qEnvironmentVariableIsSet("DNURBS_TEST_HOOKS")) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(req.value(QStringLiteral("ms")).toInt());
        const size_t want = size_t(std::max(0, req.value(QStringLiteral("mb")).toInt())) * 1024 * 1024, step = 16 * 1024 * 1024;
        std::vector<std::unique_ptr<char[]>> held;
        for (size_t got = 0; got < want; got += step) {
            held.emplace_back(new char[step]);
            for (size_t i = 0; i < step; i += 4096) held.back()[i] = char(i);  // touched, so it counts
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return QJsonObject{{"ok", true}, {"note", QStringLiteral("busy done")}};
    }
    // For tests/mcp/test_long_commands_live.py only (DNURBS_TEST_HOOKS set): work that says its progress for `ms`, as a
    // long command does (the same progress window and the same turn of the event loop), and ends early when stopped.
    if (cmd == u"test_compute" && qEnvironmentVariableIsSet("DNURBS_TEST_HOOKS")) {
        const int ms = std::max(1, req.value(QStringLiteral("ms")).toInt());
        QElapsedTimer t;
        t.start();
        // mb: holds that much memory, 16 MB more at each step (tests/mcp/test_mcp_headless_watch.py: near the memory limit).
        const size_t want = size_t(std::max(0, req.value(QStringLiteral("mb")).toInt())) * 1024 * 1024, step = 16 * 1024 * 1024;
        std::vector<std::unique_ptr<char[]>> held;
        bool stopped = false;
        while (!stopped && t.elapsed() < ms) {
            if (held.size() * step < want) {
                held.emplace_back(new char[step]);
                for (size_t i = 0; i < step; i += 4096) held.back()[i] = char(i);  // touched, so it counts
            }
            stopped = !showProgress("Test work", std::min(0.99, double(t.elapsed()) / ms));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!stopped) showProgress("Test work", 1.0);
        return QJsonObject{{"ok", true}, {"note", stopped ? QStringLiteral("stopped") : QStringLiteral("done")}, {"ms", qint64(t.elapsed())}};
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

QStringList MainWindow::askedPaths(const QString& said, const QString& detail)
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
    return paths;
}

QString MainWindow::canonicalFile(const QString& path) { return canonicalPath(path); }

bool MainWindow::headlessAllows(const QString& said, const QString& detail, bool reading)
{
    const QStringList paths = askedPaths(said, detail);
    QStringList allowed = m_headlessSetup.files;
    allowed << m_headlessSetup.recoveryDir;
    if (reading) allowed << m_headlessSetup.readFiles;  // 2026-12-24: folders that may be read, never written
    bool ok = !paths.isEmpty();
    for (const QString& p : paths) {
        const QString c = canonicalPath(p);
        bool in = false;
        for (const QString& a : allowed) {
            const QString ca = canonicalPath(a);
            // "/" given as a folder to read from: everything (a developer's own machine; tools/eval gives it).
            if (c == ca || (QFileInfo(ca).isDir() && c.startsWith(ca.endsWith(QLatin1Char('/')) ? ca : ca + QLatin1Char('/')))) in = true;
        }
        ok = ok && in;
    }
    m_headlessRefused = !ok;
    if (reading)
        say(ok ? QStringLiteral("[AI] headless: read (in a --files or --read-files folder): %1").arg(said)
               : QStringLiteral("[AI] headless: not read (not in a --files or --read-files folder): %1").arg(said));
    else
        say(ok ? QStringLiteral("[AI] headless: allowed (in a --files folder): %1").arg(said)
               : QStringLiteral("[AI] headless: not allowed (nobody to ask, not in a --files folder): %1").arg(said));
    return ok;
}

QString MainWindow::headlessReadRefusedText() const
{
    QStringList allowed = m_headlessSetup.files;
    allowed << m_headlessSetup.readFiles << m_headlessSetup.recoveryDir;
    return QStringLiteral("This Sophicfire runs headless and was started with --files: it reads files only from the folders it was started "
                          "with (--files, --read-files, the --open file, its recovery folder): %1. Give the file's whole path inside one "
                          "of them, or start it with --read-files <folder> for a folder it may read and not write.")
        .arg(allowed.join(QStringLiteral(", ")));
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

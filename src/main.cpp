// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include <QApplication>

#include "AppPlaces.h"
#include "McpBridge.h"
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QFontInfo>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QStyleHints>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QSurfaceFormat>
#include <QTimer>
#include <clocale>
#include <cstring>

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>

#include "Language.h"
#include "OldName.h"
#include "ProgramOptions.h"  // card document_settings
#include "DwgConverter.h"
#include "SkpWorker.h"
#include "core/Skp.h"
#include "MainWindow.h"
#include "PlaceholderIcon.h"
#include "Registry.h"
#include "core/File3dm.h"
#include "core/JewelryReady.h"  // card 66E
#include "core/SolidKernel.h"
#include "core/commands/FaceOpsCommands.h"
#ifdef DNURBS_HAS_OCCT
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctStretch.h"
#include "occt/OcctFaceOps.h"  // batch 25B
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctExchange.h"  // card STEP-IGES
#endif
#include "AppAwake.h"  // card 56B (card 64E's keepHeadlessAwake moved there)
#include "StartupTrace.h"  // card 56D
#ifdef DNURBS_HAS_SPARKLE
#include "UpdateCheck.h"  // card RELEASE
#endif

int main(int argc, char** argv)
{
    dn::startupMark("main");  // card 56D: DNURBS_STARTUP_TRACE=1
    // `DNURBS --mcp` (docs/commands/mcp.md): the MCP server an AI client starts; no window, it talks to the DNURBS the
    // user has open through the control channel.
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--mcp")) {
            const char* socket = nullptr;
            for (int j = 1; j + 1 < argc; ++j)
                if (!std::strcmp(argv[j], "--control-socket")) socket = argv[j + 1];
            return runMcpBridge(argc, argv, socket);
        }
    // `Sophicfire --skp-worker ...` (docs/commands/skp.md): a SketchUp file read or written in a process of its own.
    if (argc > 1 && !std::strcmp(argv[1], "--skp-worker")) {
#ifdef Q_OS_WIN  // the words as UTF-8 (argv is in the system's code page)
        QCoreApplication words(argc, argv);
        std::vector<std::string> args;
        for (const QString& a : QCoreApplication::arguments().mid(2)) args.push_back(a.toStdString());
#else
        const std::vector<std::string> args(argv + 2, argv + argc);
#endif
        std::setlocale(LC_CTYPE, "C");
        dn::initOpenNurbs();
        return dn::skpWorkerMain(args);
    }
    // Viewports draw with OpenGL 4.1 core, multisampled for smooth lines, with a depth buffer.
    QSurfaceFormat format;
    format.setVersion(4, 1);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSamples(4);
    format.setDepthBufferSize(24);
    QSurfaceFormat::setDefaultFormat(format);
    // Screenshot and save runs (for checks) work without showing a window or taking a Dock icon.
    bool quiet = false, headless = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--screenshot") || !std::strcmp(argv[i], "--save-as")) quiet = true;
        if (!std::strcmp(argv[i], "--headless")) headless = quiet = true;
    }
    if (quiet) qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");
    // Card 60D (docs/commands/batch60_ai_reliability.md): headless, no window on screen and no Dock icon. On the Mac and Windows Qt's
    // offscreen platform has no OpenGL (the viewports could not draw, so no screenshots): the usual platform there, with
    // every window kept off the screen (MainWindowHeadless.cpp).
    // DNURBS_HEADLESS_PLATFORM names one to use instead (offscreen on the Mac: no pictures, less memory).
    // Linux: X11 where there is one (on a Wayland desktop through XWayland: panels and windows are put at places of their own,
    // which Wayland does not let a program do), and as on the Mac when headless; with no screen at all, offscreen.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        if (headless && qEnvironmentVariableIsSet("DNURBS_HEADLESS_PLATFORM")) qputenv("QT_QPA_PLATFORM", qgetenv("DNURBS_HEADLESS_PLATFORM"));
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
        else if (!qEnvironmentVariableIsEmpty("DISPLAY")) qputenv("QT_QPA_PLATFORM", "xcb");
        else if (headless) qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    }
    QApplication app(argc, argv);
    dn::startupMark("QApplication");
    // 修正 2026-11-19 (user: a Chinese layer name came out as "�"): Qt takes the system's locale for the C library, and
    // on macOS its character classes then treat the byte 0xA0 (in 格, E6 A0 BC, and many Chinese characters) as a space,
    // so std::isspace split names in the middle of a character (and tolower and the like could change such bytes). The
    // C library's character classes back to plain ASCII; Qt's own text handling and number formats are not affected.
    std::setlocale(LC_CTYPE, "C");
    // The interface is light, whatever the system is set to (the user, 2026-12-25: "只要浅色"). The icons and the
    // windows' own colours are drawn for a light interface: on a dark system the icons' ink lines could not be seen and
    // the status bar's light buttons got white text. No dark theme and no switch: one look, kept right.
    // Card 39I2: pictures of the callout cards' dark form from a test instance (DNURBS_CALLOUT_THEME=dark).
    QGuiApplication::styleHints()->setColorScheme(qgetenv("DNURBS_CALLOUT_THEME") == "dark" ? Qt::ColorScheme::Dark
                                                                                              : Qt::ColorScheme::Light);
    dn::initOpenNurbs();
    QApplication::setApplicationName(QStringLiteral("Sophicfire"));
    QApplication::setOrganizationName(QStringLiteral("Sophicfire"));
#ifdef Q_OS_LINUX  // the Mac and Windows take the icon from the program itself
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/legal/app-icon.svg")));
    QGuiApplication::setDesktopFileName(QStringLiteral("sophicfire"));
    // Where the desktop names no font and fontconfig falls on a typewriter face, one of the usual interface fonts instead.
    if (QFont ui = QApplication::font(); QFontInfo(ui).fixedPitch()) {
        const QStringList have = QFontDatabase::families();
        for (const char* name : {"Ubuntu Sans", "Ubuntu", "Noto Sans", "Cantarell", "DejaVu Sans", "Liberation Sans", "Noto Sans CJK SC"})
            if (have.contains(QLatin1String(name))) {
                ui.setFamily(QLatin1String(name));
                QApplication::setFont(ui);
                break;
            }
    }
#endif
    QApplication::setApplicationVersion(QStringLiteral(DNURBS_APP_VERSION));  // card RELEASE: project() in CMakeLists.txt
    // DNURBS_SETTINGS_DIR: the app's settings kept in an ini file in that folder instead of the system's preferences
    // (a second copy run for checks leaves the everyday settings alone).
    if (const QString dir = qEnvironmentVariable("DNURBS_SETTINGS_DIR"); !dir.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
    } else {
        // Renamed from DNURBS (2026-11-24): the old settings and data folder copied along on the first start (OldName.h).
        QSettings now;
        dn::takeOldSettings(QSettings(QStringLiteral("DNURBS"), QStringLiteral("DNURBS")), now);
        const QString support = dn::supportRoot() + u'/';
        dn::takeOldFolder(support + QStringLiteral("DNURBS"), support + QStringLiteral("Sophicfire"));
    }

    // FilletEdge and ChamferEdge with OCCT when it is built in, and the kernel chosen in Settings > Modeling
    // (docs/commands/fillet_drag.md).
#ifdef DNURBS_HAS_OCCT
    dn::occt::installEdgeRounding();
    dn::occt::installFaceOffsetting();  // batch 19: MoveFace on curved solids
    dn::occt::installDirectEdit();      // batch 25: pushed faces stretch, pushes join or carve (direct_pick_drag.md)
    dn::occt::installFaceOps();         // batch 25B: OffsetFace, DraftFace, Thicken (docs/commands/offset_draft_thicken.md)
    dn::FaceOpCommand::setBackground(true);
    dn::occt::installFeatureRemoval();  // batch 25C: RemoveFeature (docs/commands/remove_feature.md)
    dn::occt::installCadExchange();     // card STEP-IGES: STEP and IGES files (docs/commands/step_iges.md)
#endif
    dn::options::loadViewOptions();  // Settings > View (docs/commands/document_settings.md)
    dn::jewelry::ready::installPieceHook();  // card 66E: every JewelryPiece (and size set) checked for production
    dn::options::applyUndoMemoryLimit();  // card UNDO1: Settings > General's undo memory limit
    if (auto k = dn::parseKernel(QSettings().value(QStringLiteral("modeling/kernel")).toString().toStdString()))
        dn::setSolidKernel(*k);

    dn::startupMark("settings, kernels, options");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption registryDir(QStringLiteral("registry"),
                                   QStringLiteral("Load the registry from <dir> instead of the built-in copy."),
                                   QStringLiteral("dir"), QStringLiteral(":/registry"));
    QCommandLineOption screenshot(QStringLiteral("screenshot"),
                                  QStringLiteral("Save a screenshot of the main window to <file> and quit."),
                                  QStringLiteral("file"));
    QCommandLineOption run(QStringLiteral("run"),
                           QStringLiteral("Type these command-line inputs at start-up, separated by ';' (for tests and demos)."),
                           QStringLiteral("inputs"));
    QCommandLineOption saveAs(QStringLiteral("save-as"),
                              QStringLiteral("After --run, save the model to <file> (for tests)."), QStringLiteral("file"));
    QCommandLineOption iconSheet(QStringLiteral("icon-sheet"),
                                 QStringLiteral("Render all of Sophicfire's own icons at several sizes to <file> and quit."),
                                 QStringLiteral("file"));
    QCommandLineOption orbit(QStringLiteral("orbit"),
                             QStringLiteral("Turn the Perspective viewport by a drag of <dx,dy> pixels (for screenshots)."),
                             QStringLiteral("dx,dy"));
    QCommandLineOption hover(QStringLiteral("hover"),
                             QStringLiteral("Move a simulated cursor to world point x,y,z (+dx,dy pixels) in a viewport: "
                                            "<view,x,y,z[,dx,dy]> (for screenshots)."),
                             QStringLiteral("spec"));
    QCommandLineOption flyout(QStringLiteral("flyout"),
                              QStringLiteral("Open the flyout toolbar <id> (for screenshots: drawn at the window's left)."),
                              QStringLiteral("id"));
    QCommandLineOption hoverCorner(QStringLiteral("hover-corner"),
                                   QStringLiteral("Put a simulated cursor on the flyout corner of the button for <action> (for screenshots)."),
                                   QStringLiteral("action"));
    QCommandLineOption gumballDrag(QStringLiteral("gumball-drag"),
                                   QStringLiteral("Press a gumball handle and drag it without letting go: "
                                                  "viewport,part,dx,dy, e.g. Top,RotateZ,40,30 (for screenshots)."),
                                   QStringLiteral("spec"));
    QCommandLineOption benchOrbit(QStringLiteral("bench-orbit"),
                                  QStringLiteral("Turn the Perspective viewport <n> times, print the time per frame, and quit."),
                                  QStringLiteral("n"));
    QCommandLineOption benchSculpt(QStringLiteral("bench-sculpt"),
                                   QStringLiteral("Make a ball of about <faces> triangles, sculpt set strokes over it, print the time per move and the memory, and quit."),
                                   QStringLiteral("faces"));
    QCommandLineOption viewsFrom(QStringLiteral("views-from"),
                                 QStringLiteral("Set the viewports as a Markup's 说明.json saved them (to see a marked-up problem again)."),  // i18n: not shown
                                 QStringLiteral("json"));
    QCommandLineOption language(QStringLiteral("language"),
                                QStringLiteral("The interface's language for this run: en or zh_CN (default: the setting, else the system's)."),
                                QStringLiteral("lang"));
    QCommandLineOption control(QStringLiteral("control"),
                               QStringLiteral("Start with Allow AI Control on (docs/commands/control_channel.md)."));
    QCommandLineOption controlSocket(QStringLiteral("control-socket"),
                                     QStringLiteral("The control channel's socket file (default: ~/Library/Application Support/Sophicfire/control.sock)."),
                                     QStringLiteral("path"));
    // Card 60D: no window on screen, worked through the control channel only (docs/commands/batch60_ai_reliability.md).
    QCommandLineOption headlessOpt(QStringLiteral("headless"),
                                   QStringLiteral("No window on screen: worked only through the control channel (AI control on). On quit "
                                                  "unsaved changes go to a recovery file, nothing is asked."));
    QCommandLineOption openOpt(QStringLiteral("open"), QStringLiteral("A .3dm file to open at start."), QStringLiteral("file"));
    QCommandLineOption filesOpt(QStringLiteral("files"),
                                QStringLiteral("Headless: a folder where save_as may write without asking (repeatable); once given, Import, Open, Insert and dn.readText read only there and in --read-files."), QStringLiteral("folder"));
    // 2026-12-24 (docs/commands/feedback_0_4_0.md): with --files given, a file command that only reads (Import, Open,
    // Insert ...) reads only there too; --read-files adds folders that may be read and never written (a shared library).
    QCommandLineOption readFilesOpt(QStringLiteral("read-files"),
                                    QStringLiteral("Headless: a folder (or a file) an AI client may read from but not write to; may be given several times."),
                                    QStringLiteral("path"));
    QCommandLineOption recoveryOpt(QStringLiteral("recovery-dir"),
                                   QStringLiteral("Headless: where unsaved changes go on quit (default: the temporary folder's sophicfire-headless)."),
                                   QStringLiteral("folder"));
    QCommandLineOption parentOpt(QStringLiteral("parent-pid"), QStringLiteral("Headless: quit when this process is gone."), QStringLiteral("pid"));
    parentOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    // 2026-12-25: given by the MCP bridge to the headless Sophicfire it starts after one that was stopped or crashed: the
    // copy of the model that one kept, and the model's own file it goes on as (MainWindow::headlessRecover).
    QCommandLineOption recoverOpt(QStringLiteral("recover"), QStringLiteral("Headless: the kept copy of a model to go on from."), QStringLiteral("file"));
    recoverOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption recoverAsOpt(QStringLiteral("recover-as"), QStringLiteral("Headless: the file that model is saved as."), QStringLiteral("file"));
    recoverAsOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    cli.addOptions({registryDir, screenshot, run, saveAs, iconSheet, orbit, hover, flyout, hoverCorner, gumballDrag, benchOrbit, benchSculpt, viewsFrom,
                    control, controlSocket, language, headlessOpt, openOpt, filesOpt, readFilesOpt, recoveryOpt, parentOpt, recoverOpt, recoverAsOpt});
    cli.addPositionalArgument(QStringLiteral("file"), QStringLiteral("A .3dm file to open."));
    cli.process(app);
    dn::installLanguage(cli.value(language));

#ifdef Q_OS_WIN
    // The viewports need OpenGL 3.3, and with less nothing at all is drawn, menus included: say so instead of a white window
    // (a graphics driver missing or very old, some remote desktops and virtual machines).
    {
        QOffscreenSurface surface;
        surface.create();
        QOpenGLContext gl;
        const bool made = gl.create() && gl.makeCurrent(&surface);
        const auto version = made ? gl.format().version() : std::pair<int, int>(0, 0);
        if (made) gl.doneCurrent();
        if (version < std::pair<int, int>(3, 3)) {
            std::fprintf(stderr, "Sophicfire: OpenGL %d.%d; 3.3 or later is needed\n", version.first, version.second);
            if (!quiet)
                QMessageBox::critical(nullptr, QStringLiteral("Sophicfire"),
                                      qtr("Sophicfire draws with OpenGL 3.3 or later, and this computer offers %1.%2. Install the graphics card's "
                                          "driver from its maker (NVIDIA, AMD or Intel), then start Sophicfire again. Through a remote desktop or in "
                                          "a virtual machine, start it on the computer itself.").arg(version.first).arg(version.second));
            if (!headless) return 5;  // headless it still models; only its pictures are empty
        }
    }
#endif
    dn::startupMark("command line, language");
    Registry registry;
    QString error;
    if (!registry.load(cli.value(registryDir), &error)) {
        QMessageBox::critical(nullptr, QStringLiteral("Sophicfire"), qtr("Cannot read the command registry: %1", error));
        return 1;
    }
    // The registry's names of menus, buttons and tabs in the interface's language (registry/i18n/<lang>.json).
    if (QFile f(cli.value(registryDir) + QStringLiteral("/i18n/%1.json").arg(dn::currentLanguage())); f.open(QIODevice::ReadOnly)) {
        QHash<QString, QString> names;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it) names.insert(it.key(), it.value().toString());
        dn::addTranslations(names);
    }

    if (cli.isSet(iconSheet)) {
        // One row per icon: 16, 24, 32 and 64 px on the toolbar background, then the command id.
        const QStringList files = QDir(QStringLiteral(":/assets/icons")).entryList({QStringLiteral("*.svg")});
        const int sizes[] = {16, 24, 32, 64};
        QImage img(560, 24 + 80 * int(files.size()), QImage::Format_ARGB32);
        img.fill(QColor(236, 236, 236));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        for (int r = 0; r < files.size(); ++r) {
            const QString id = files[r].chopped(4);
            int x = 16;
            for (int sz : sizes) {
                const QIcon icon = PlaceholderIcon::forCommand(id, id, true);
                p.drawPixmap(x, 12 + 80 * r + (64 - sz) / 2, icon.pixmap(sz, sz));
                x += sz + 24;
            }
            p.setPen(Qt::black);
            p.drawText(x + 8, 12 + 80 * r + 36, id);
        }
        return img.save(cli.value(iconSheet)) ? 0 : 2;
    }

    // The first window; New and Open make more (each deletes itself when closed, the program quits after
    // the last one).
    dn::startupMark("registry and its names");
    dn::dwg::install();  // card DWG-A: a .dwg is opened through the converter the user installed (docs/commands/dwg_import.md)
    dn::skp::install();  // SketchUp files (docs/commands/skp.md)
    MainWindow& window = *new MainWindow(registry);
    dn::startupMark("main window built");
    if (quiet) window.setAttribute(Qt::WA_DontShowOnScreen);  // rendered and grabbed, never on screen
    const QString recover = headless ? cli.value(recoverOpt) : QString(), recoverAs = cli.value(recoverAsOpt);
    const QString toOpen = !recover.isEmpty() ? recoverAs : cli.isSet(openOpt) ? cli.value(openOpt) : cli.positionalArguments().value(0);
    // Card 64E, 56B: an instance that exists to answer AI calls (headless, or started with --control) is kept out of App
    // Nap for its whole life; a windowed one with AI control turned on later holds it while requests come
    // (ControlServer, AppAwake.h).
    if (headless || cli.isSet(control))
        dn::awake::holdForLife(headless ? "Sophicfire headless: answering AI calls" : "Sophicfire --control: answering AI calls");
    if (headless) {  // card 60D
        MainWindow::HeadlessSetup setup;
        setup.recoveryDir = cli.value(recoveryOpt);
        for (const QString& f : cli.values(filesOpt)) setup.files << QFileInfo(f).absoluteFilePath();
        setup.filesGiven = cli.isSet(filesOpt);
        for (const QString& f : cli.values(readFilesOpt)) setup.readFiles << QFileInfo(f).absoluteFilePath();
        if (!toOpen.isEmpty()) setup.files << QFileInfo(toOpen).absoluteFilePath();  // Save writes it back
        setup.parentPid = cli.value(parentOpt).toLongLong();
        window.setHeadless(setup);
    }
    window.show();
#ifdef DNURBS_HAS_SPARKLE
    if (!quiet) dn::update::start();  // card RELEASE: the update check (docs/commands/release.md), never in test runs
#endif
    dn::startupMark("main window shown");
    if (!recover.isEmpty()) {
        if (!window.headlessRecover(recover, recoverAs)) {
            std::fprintf(stderr, "sophicfire-headless: cannot open the kept copy %s\n", qPrintable(recover));
            return 4;
        }
    } else if (!toOpen.isEmpty()) {
        if (!window.openFile(toOpen) && headless) {
            std::fprintf(stderr, "sophicfire-headless: cannot open %s\n", qPrintable(toOpen));
            return 4;
        }
    }
    // Card document_settings: Settings > General > At start, the last model; then what a crash left autosaved.
    else if (!quiet && !cli.isSet(run) && dn::options::openAtStart() == dn::options::OpenAtStart::LastFile &&
             QFileInfo::exists(dn::options::lastFile()))
        window.openFile(dn::options::lastFile());
    if (!quiet && !cli.isSet(screenshot) && !cli.isSet(benchOrbit) && !cli.isSet(benchSculpt))
        QTimer::singleShot(0, &window, [] { MainWindow::offerRecovery(); });
    if (cli.isSet(controlSocket)) window.setControlSocketPath(cli.value(controlSocket));
    if (cli.isSet(control) || headless) window.setAiControl(true);
    dn::startupMark(window.aiControl() ? "control channel listening" : "ready (AI control off)");
    if (headless && !window.aiControl()) {
        std::fprintf(stderr, "sophicfire-headless: the control channel could not start\n");
        return 5;
    }
    if (cli.isSet(viewsFrom) && !window.restoreViews(cli.value(viewsFrom))) std::fprintf(stderr, "Cannot read %s\n", qPrintable(cli.value(viewsFrom)));
    if (cli.isSet(run)) window.typeInputs(cli.value(run).split(u';'));
    if (cli.isSet(hover)) {
        const QStringList h = cli.value(hover).split(u',');
        if (h.size() >= 4)
            QTimer::singleShot(300, &window, [&window, h] {
                window.hoverAt(h[0], ON_3dPoint(h[1].toDouble(), h[2].toDouble(), h[3].toDouble()),
                               h.size() >= 6 ? QPointF(h[4].toDouble(), h[5].toDouble()) : QPointF());
            });
    }
    if (cli.isSet(orbit)) {
        const QStringList d = cli.value(orbit).split(u',');
        if (d.size() == 2) window.orbitPerspective(d[0].toDouble(), d[1].toDouble());
    }
    if (cli.isSet(flyout)) window.openFlyoutForCheck(cli.value(flyout));
    if (cli.isSet(hoverCorner)) {
        const QString id = cli.value(hoverCorner);
        QTimer::singleShot(300, &window, [&window, id] { window.hoverButtonCorner(id); });
    }
    if (cli.isSet(gumballDrag)) {
        const QStringList d = cli.value(gumballDrag).split(u',');
        if (d.size() == 4)
            QTimer::singleShot(300, &window, [&window, d] {
                window.dragGumballForCheck(d[0], d[1], QPointF(d[2].toDouble(), d[3].toDouble()));
            });
    }
    if (cli.isSet(saveAs) && !window.saveTo(cli.value(saveAs))) return 3;
    if (cli.isSet(benchSculpt)) {
        const int n = cli.value(benchSculpt).toInt();
        QTimer::singleShot(800, &window, [&window, n] {
            window.benchSculpt(n);
            QCoreApplication::exit(0);
        });
    }
    if (cli.isSet(benchOrbit)) {
        const int n = cli.value(benchOrbit).toInt();
        QTimer::singleShot(800, &window, [&window, n] {
            window.benchOrbit(n);
            QCoreApplication::quit();
        });
    }

    if (cli.isSet(screenshot)) {
        const QString path = cli.value(screenshot);
        QTimer::singleShot(600, &window, [&window, path] {
            QPixmap shot = window.grab();
            if (QWidget* f = window.openFlyout()) {  // a popup is its own window: draw it in
                QPainter p(&shot);
                p.drawPixmap(QPoint(130, 300) * 1, f->grab());
            }
            if (QWidget* m = window.matchList()) {  // the command line's match list, where it shows
                QPainter p(&shot);
                p.drawPixmap(window.mapFromGlobal(m->mapToGlobal(QPoint(0, 0))), m->grab());
            }
            const bool ok = shot.save(path);
            QApplication::exit(ok ? 0 : 2);
        });
    }
    return app.exec();
}

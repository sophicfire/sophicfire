// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card document_settings (docs/commands/document_settings.md): DocumentProperties (File > Settings...) and the pages
// MeshDocumentProperties / DocumentPropertiesPageLinetypes open; Options (DNURBS > Settings...) and AlerterSettings;
// OptionsExport / OptionsImport; autosave every few minutes and the offer to open what was autosaved after a crash.
// The settings' work is in core/DocSettings and ProgramOptions (tested there); here are the windows and the timer.

#include "MainWindow.h"
#include "Language.h"

#include <filesystem>

#include <QApplication>
#include <QDir>
#include <QLocale>
#include <QStatusBar>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QWindow>

#include "DocumentPropertiesDialog.h"
#include "ProgramOptions.h"
#include "SettingsDialog.h"
#include "ViewportWidget.h"
#include "core/DocSettings.h"
#include "core/File3dm.h"
#include "core/Framing.h"
#include "core/Meshing.h"
#include "core/Shadows.h"
#include "core/Units.h"

namespace opt = dn::options;

void MainWindow::setUniversalCPlanes(bool on)
{
    ViewportWidget::setUniversalCPlanes(on, activeViewport());  // turned on: the active viewport's plane goes to all
    if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
    QSettings().setValue(QStringLiteral("modeling/universalCPlanes"), on);
    say(on ? qtr("Universal construction planes: every viewport has the same construction plane.")
           : qtr("Standard construction planes: each viewport has its own construction plane."));
}

void MainWindow::installSettingsHooks()
{
    static int windows = 0;
    m_autosaveNumber = ++windows;
    // Card B-A: universal construction planes, as last chosen; the Settings window's Modeling Aids box goes through here.
    ViewportWidget::setUniversalCPlanes(QSettings().value(QStringLiteral("modeling/universalCPlanes"), false).toBool(), activeViewport());
    SettingsDialog::universalCPlanesChanged() = [this](bool on) { setUniversalCPlanes(on); };
    SettingsDialog::universalCPlanesNow() = [] { return ViewportWidget::universalCPlanes(); };
    // The display mesh precision is the file's: the window in front puts its own in use.
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* w) {
        if (w && w == windowHandle()) dn::setDisplayPrecision(m_doc.docExtras().mesh);
    });
    // Autosave: checked every 15 seconds whether the model has changes older than the interval that are not autosaved.
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(15000);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::autosaveTick);
    m_autosaveTimer->start();
}

void MainWindow::documentSettingsChanged()
{
    if (isActiveWindow() || windows().size() <= 1) dn::setDisplayPrecision(m_doc.docExtras().mesh);
    if (!m_loading && !m_autosaveDue) {
        m_autosaveDue = true;
        m_autosaveSince = QDateTime::currentDateTime();
    }
}

void MainWindow::alert(const QString& id, const QString& text)
{
    opt::deliverAlert(id, text, [this](const QString& s) { say(s); }, [this, id](const QString& s) {
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("Sophicfire"), s, QMessageBox::Ok, this);
        box->setObjectName(QStringLiteral("alert_") + id);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    });
}

// ---------------------------------------------------------------- commands

bool MainWindow::runSettingsCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed().toLower();
    QString rest = text.section(u' ', 1).trimmed();
    if (rest.size() > 1 && rest.startsWith(u'"') && rest.endsWith(u'"')) rest = rest.mid(1, rest.size() - 2);

    if (name == u"documentproperties" || name == u"meshdocumentproperties" || name == u"documentpropertiespagelinetypes") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        const QString page = name == u"meshdocumentproperties"            ? QStringLiteral("Mesh")
                             : name == u"documentpropertiespagelinetypes" ? QStringLiteral("Linetypes")
                             : rest.isEmpty()                             ? QStringLiteral("Units")
                                                                          : rest;
        showDocumentProperties(page);
        return true;
    }
    if (name == u"options" || name == u"alertersettings") {
        // Card B-A (docs/commands/buttons_finish.md): the toolbar buttons that run Options with a word after it.
        const QString key = QString(rest).remove(u' ').remove(u':').toLower();
        if (key == u"togglelinkedviewports") {  // Viewport Layout's right click: linked viewports on or off, no window
            const auto on = cameraAction(QStringLiteral("linkviews"), -1);
            say(on && *on ? qtr("Linked viewports on.") : qtr("Linked viewports off."));
            return true;
        }
        if (key == u"modelingaidsuniversalcplanes" || key == u"modelingaidsstandardcplanes") {  // the CPlanes toolbar
            setUniversalCPlanes(key == u"modelingaidsuniversalcplanes");
            rest = QStringLiteral("Modeling Aids");
        } else if (key == u"modelingaids" || key == u"smarttrack") {
            rest = QStringLiteral("Modeling Aids");
        }
        if (!m_settingsDialog) {
            m_settingsDialog = new SettingsDialog(this);
            m_settingsDialog->setAttribute(Qt::WA_DeleteOnClose);
        }
        m_settingsDialog->showPage(name == u"alertersettings" ? QStringLiteral("Alerts") : rest.isEmpty() ? QStringLiteral("General") : rest);
        m_settingsDialog->show();
        m_settingsDialog->raise();
        m_settingsDialog->activateWindow();
        return true;
    }
    if (name == u"optionsexport" || name == u"-optionsexport") {
        QString path = rest;
        if (path.isEmpty())
            path = QFileDialog::getSaveFileName(this, qtr("Export Settings"), QStringLiteral("Sophicfire settings.json"),
                                                qtr("Settings (*.json)"));
        if (path.isEmpty()) return true;
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) path += QStringLiteral(".json");
        QString error;
        int n = 0;
        if (opt::exportOptions(path, &error, &n)) say(qtr("OptionsExport: %1 settings written to %2.", n, path));
        else alert(QStringLiteral("saveFailed"), qtr("OptionsExport: cannot write %1: %2", path, error));
        return true;
    }
    if (name == u"optionsimport" || name == u"-optionsimport") {
        QString path = rest;
        if (path.isEmpty())
            path = QFileDialog::getOpenFileName(this, qtr("Import Settings"), QString(), qtr("Settings (*.json)"));
        if (path.isEmpty()) return true;
        opt::ImportReport report;
        QString error;
        if (!opt::importOptions(path, report, &error)) {
            alert(QStringLiteral("openFailed"), qtr("OptionsImport: cannot read %1: %2", path, error));
            return true;
        }
        settingsImported();
        if (report.interfaceFile) interfaceImported();  // ExportRuiFile's file (docs/commands/scripting_extensions.md)
        say(qtr("OptionsImport: %1 settings read from %2.", report.read, QFileInfo(path).fileName()));
        if (!report.skipped.isEmpty())
            alert(QStringLiteral("optionsImport"),
                  qtr("OptionsImport: %1 settings skipped (not known to this Sophicfire): %2", int(report.skipped.size()),
                      report.skipped.join(QStringLiteral(", "))));
        return true;
    }
    return false;
}

void MainWindow::settingsImported()
{
    // What the running program holds from the settings: read again (the language from the next start).
    opt::loadViewOptions();
    opt::applyUndoMemoryLimit();  // card UNDO1
    if (m_settingsDialog) m_settingsDialog->close();  // shown again from the new values when asked
    for (auto* v : m_viewports) v->update();
}

void MainWindow::showDocumentProperties(const QString& page)
{
    if (m_docProps) m_docProps->close();
    m_docProps = new DocumentPropertiesDialog(m_doc.settings(), this);
    m_docProps->setAttribute(Qt::WA_DeleteOnClose);
    m_docProps->setApplyHandler([this](const dn::DocSettings& s) { return applyDocumentSettings(s); });
    m_docProps->showPage(page);
    m_docProps->show();
    m_docProps->raise();
    m_docProps->activateWindow();
}

bool MainWindow::applyDocumentSettings(const dn::DocSettings& s)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    const dn::DocSettings was = m_doc.settings();
    bool scale = false;
    if (s.units != was.units) {
        // As the status bar's units button asks: scale the model or only read its numbers in the new units.
        const QString a = QString::fromStdString(dn::unitsName(was.units)), b = QString::fromStdString(dn::unitsName(s.units));
        QMessageBox box(this);
        box.setWindowTitle(qtr("Units"));
        box.setText(qtr("Change the units from %1 to %2.").arg(a, b));
        box.setInformativeText(qtr("Scale model: the objects keep their real size, their numbers are converted (×%1).\nDon't scale: the numbers stay, the objects are read in the new units.")
                                   .arg(ON::UnitScale(was.units, s.units), 0, 'g', 6));
        QPushButton* yes = box.addButton(qtr("Scale model"), QMessageBox::AcceptRole);
        QPushButton* keep = box.addButton(qtr("Don't scale"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(yes);
        box.exec();
        if (box.clickedButton() != yes && box.clickedButton() != keep) return false;
        scale = box.clickedButton() == yes;
    }
    if (s == was) return true;
    const int n = dn::applyDocumentSettings(m_doc, s, scale);
    dn::setDisplayPrecision(m_doc.docExtras().mesh);
    updateUnitsStatus();
    if (scale) for (auto* vp : m_viewports) vp->zoomTo(dn::zoomBox(m_doc, false));
    locationToShadows();
    say(scale ? qtr("Document settings changed (%1 objects scaled).", n) : qtr("Document settings changed."));
    return true;
}

void MainWindow::locationToShadows()
{
    // Shadows' sun from the file's place on earth (when it has one).
    const dn::EarthLocation& l = m_doc.docExtras().location;
    if (!l.set) return;
    dn::ShadowSettings sh = dn::shadowSettings();
    if (sh.latitude == l.latitude && sh.longitude == l.longitude && dn::zoneFits(sh.longitude, sh.timeZone)) return;
    sh.latitude = l.latitude;
    dn::setLongitude(sh, l.longitude);  // the time zone with it: 12:30 there, not here
    dn::setShadowSettings(sh);
    if (dn::shadowSettingsChanged()) dn::shadowSettingsChanged()();
}

// ---------------------------------------------------------------- autosave

void MainWindow::autosaveTick()
{
    if (headless()) return;  // card 60D: its changes go to the recovery file on quit, not to the user's autosave folder
    if (!opt::autosaveOn() || !m_autosaveDue || !isWindowModified() || m_autosaveJob || m_workingInBackground) return;
    if (m_autosaveSince.secsTo(QDateTime::currentDateTime()) < 60 * opt::autosaveMinutes()) return;
    autosaveNow();
}

// 2026-12-30: written from a copy of the document on a thread of its own (every window stood still for seconds on a large
// model), under a temporary name, put in the last autosave's place when whole.
struct AutosaveJob {
    QString part;
    bool ok = false;
    std::string error;
    std::unique_ptr<QThread> thread;
};

namespace {
QList<std::shared_ptr<AutosaveJob>>& autosaveJobs()
{
    static auto* jobs = new QList<std::shared_ptr<AutosaveJob>>;
    return *jobs;
}
}  // namespace

std::shared_ptr<const dn::Document> MainWindow::documentCopy() const
{
    m_doc.nodeGraph();
    return std::make_shared<const dn::Document>(m_doc);
}

void MainWindow::autosaveNow()
{
    const QString title = windowTitle().remove(QStringLiteral("[*]"));
    if (m_autosavePath.isEmpty()) m_autosavePath = opt::autosavePath(title, m_autosaveNumber);
    QDir().mkpath(QFileInfo(m_autosavePath).path());
    {
        std::vector<ON_3dmView> views;  // the viewports' views go with it, as Save writes them
        for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
        m_doc.setViewportViews(std::move(views));
    }
    m_autosaveDue = false;
    auto job = std::make_shared<AutosaveJob>();
    job->part = m_autosavePath + QStringLiteral(".part");
    job->thread.reset(QThread::create([raw = job.get(), copy = documentCopy()] {
        raw->ok = dn::write3dm(*copy, raw->part.toStdString(), &raw->error);
    }));
    job->thread->setStackSize(16 << 20);
    static const bool atQuit = [] {
        connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] {
            for (const auto& j : autosaveJobs()) j->thread->wait(), QFile::remove(j->part);
        });
        return true;
    }();
    Q_UNUSED(atQuit);
    m_autosaveJob = job;
    autosaveJobs().append(job);
    // On the main thread, also when the window is gone by then.
    connect(job->thread.get(), &QThread::finished, qApp, [self = QPointer<MainWindow>(this), weak = std::weak_ptr<AutosaveJob>(job), title] {
        const std::shared_ptr<AutosaveJob> j = weak.lock();
        if (!j) return;
        j->thread->wait();
        autosaveJobs().removeAll(j);
        if (!self || self->m_autosaveJob != j) {  // saved or closed meanwhile (finishAutosave): not needed
            QFile::remove(j->part);
            return;
        }
        self->m_autosaveJob.reset();
        self->autosaveWritten(*j, title);
    });
    job->thread->start(QThread::LowPriority);
}

void MainWindow::autosaveWritten(const AutosaveJob& job, const QString& title)
{
    std::string error = job.error;
    bool ok = job.ok;
    if (ok) {
        std::error_code ec;  // replaces the last one in one step
        std::filesystem::rename(std::filesystem::path(job.part.toStdU16String()), std::filesystem::path(m_autosavePath.toStdU16String()), ec);
        if (ec) ok = false, error = ec.message();
    }
    if (!ok) QFile::remove(job.part);
    if (!ok || !opt::writeAutosaveInfo(m_autosavePath, m_path, title)) {
        alert(QStringLiteral("autosaveFailed"), qtr("Autosave: cannot write %1: %2", m_autosavePath, QString::fromStdString(error)));
        return;
    }
    statusBar()->showMessage(qtr("Autosaved %1", title), 4000);
}

void MainWindow::finishAutosave()
{
    m_autosaveJob.reset();  // one still being written is dropped when done
    opt::removeAutosave(m_autosavePath);
    m_autosavePath.clear();
    m_autosaveDue = false;
}

void MainWindow::offerRecovery()
{
    // One question at a time, each shown without blocking (the control channel and timers go on); the next after it.
    const QList<opt::AutosaveEntry> left = opt::leftoverAutosaves();
    if (left.isEmpty() || windows().isEmpty()) return;
    const opt::AutosaveEntry e = left.front();
    const QString name = e.original.isEmpty() ? e.title : QFileInfo(e.original).fileName();
    const QString when = QLocale().toString(e.saved, QLocale::ShortFormat);
    auto* box = new QMessageBox(windows().front());
    box->setObjectName(QStringLiteral("recovery"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowTitle(QStringLiteral("Sophicfire"));
    box->setText(qtr("Sophicfire did not close normally. An automatically saved copy of %1 from %2 is left.").arg(name, when));
    box->setInformativeText(qtr("Open it to go on from there, or delete it."));
    QPushButton* open = box->addButton(qtr("Open"), QMessageBox::AcceptRole);
    QPushButton* drop = box->addButton(qtr("Delete"), QMessageBox::DestructiveRole);
    box->addButton(qtr("Later"), QMessageBox::RejectRole);
    box->setDefaultButton(open);
    connect(box, &QMessageBox::buttonClicked, box, [e, name, when, open, drop](QAbstractButton* b) {
        const bool later = b != open && b != drop;
        if (b == drop) {
            opt::removeAutosave(e.file);
        } else if (b == open && !windows().isEmpty()) {
            MainWindow* w = nullptr;
            for (MainWindow* m : windows())
                if (m->isBlank()) w = m;
            if (!w) w = windows().front()->newWindow();
            if (w->openFile(e.file)) {
                // The model goes on as its own file (Save writes there), with unsaved changes.
                w->setCurrentFile(e.original);
                w->setWindowModified(true);
                w->m_autosaveDue = true;
                w->m_autosaveSince = QDateTime::currentDateTime();
                w->say(qtr("Recovered from the autosave of %1 (%2).", name, when));
                opt::removeAutosave(e.file);
            }
        }
        if (!later) QTimer::singleShot(0, [] { offerRecovery(); });  // the next one, if any
    });
    box->open();
}

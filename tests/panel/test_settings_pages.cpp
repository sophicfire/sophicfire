// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card document_settings (docs/commands/document_settings.md): the DocumentProperties window and its pages, the Settings
// window's new pages, autosave's files and the recovery list, OptionsExport / OptionsImport, AlerterSettings. Called from
// the panel tests' main (tests/test_layers_panel.cpp) last: it points the program settings at a scratch ini file.
#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

#include "DocumentPropertiesDialog.h"
#include "ProgramOptions.h"
#include "SettingsDialog.h"
#include "core/DocSettings.h"
#include "core/Document.h"
#include "core/File3dm.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_settings_pages.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

template <class T>
T* child(QWidget* w, const char* name)
{
    return w->findChild<T*>(QString::fromLatin1(name));
}
}  // namespace

void settingsPagesChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    namespace opt = dn::options;
    // The program settings in a scratch ini file, never the everyday ones.
    QTemporaryDir scratch;
    qputenv("DNURBS_SETTINGS_DIR", scratch.path().toUtf8());
    QCoreApplication::setOrganizationName(QStringLiteral("DNURBS-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("settings-pages"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, scratch.path());
    QSettings().clear();

    // ---- DocumentProperties: rows 1, 2, 5 (the window, one undo step, the page MeshDocumentProperties opens).
    {
        dn::Document doc;
        const double was = doc.absoluteTolerance();
        DocumentPropertiesDialog d(doc.settings());
        d.setApplyHandler([&](const dn::DocSettings& s) {
            dn::applyDocumentSettings(doc, s, false);
            return true;
        });
        CHECK(d.currentPage() == "Units");
        for (const char* p : {"Mesh", "Annotation", "Linetypes", "Notes", "Location", "Units"}) CHECK(d.showPage(QString::fromLatin1(p)));
        CHECK(!d.showPage(QStringLiteral("Grid")));  // grid settings are GridOptions' (grid_snap.md)
        CHECK(d.showPage(QStringLiteral("mesh")) && d.currentPage() == "Mesh");  // MeshDocumentProperties
        CHECK(d.showPage(QStringLiteral("Linetypes")) && child<QDoubleSpinBox>(&d, "pageLinetypeScale"));  // ...PageLinetypes
        // Untouched: the same settings exactly (no change, no undo step).
        CHECK(d.settings() == doc.settings());
        child<QDoubleSpinBox>(&d, "absoluteTolerance")->setValue(0.01);
        child<QRadioButton>(&d, "coarse")->setChecked(true);
        child<QPlainTextEdit>(&d, "notes")->setPlainText(QStringLiteral("备注"));
        CHECK(!child<QDoubleSpinBox>(&d, "maxAngle")->isEnabled());  // only for Custom
        d.accept();
        CHECK(doc.absoluteTolerance() == 0.01);
        CHECK(doc.docExtras().mesh.style == dn::MeshPrecision::Coarse && doc.named().notes.text == "备注");
        CHECK(doc.undoNames().size() == 1);
        CHECK(doc.undo());
        CHECK(doc.absoluteTolerance() == was && doc.docExtras().mesh.style == dn::MeshPrecision::Smooth && doc.named().notes.text.empty());

        // Units changed with scaling: the objects keep their real size, the tolerance scales too; one step.
        doc.beginUndo("Line");
        doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
        doc.endUndo();
        dn::DocSettings s = doc.settings();
        s.units = ON::LengthUnitSystem::Centimeters;
        CHECK(dn::applyDocumentSettings(doc, s, true) == 1);
        const auto* c = ON_Curve::Cast(doc.objects().front().geometry.get());
        CHECK(c && std::fabs(c->PointAtEnd().x - 1.0) < 1e-12 && std::fabs(doc.absoluteTolerance() - was / 10) < 1e-15);
        CHECK(doc.undo() && doc.units() == ON::LengthUnitSystem::Millimeters);
    }

    // ---- Settings: the pages (Grid is not one: grid_snap.md).
    {
        SettingsDialog d;
        for (const char* p : {"General", "Files", "View", "Modeling", "Alerts"}) CHECK(d.showPage(QString::fromLatin1(p)));
        CHECK(!d.showPage(QStringLiteral("Grid")));
        // Decision 4: autosave on, every 5 minutes, into the program's data folder.
        CHECK(child<QCheckBox>(&d, "autosave")->isChecked());
        CHECK(child<QSpinBox>(&d, "autosaveMinutes")->value() == 5);
        CHECK(opt::autosaveFolder() == QDir(scratch.path()).filePath(QStringLiteral("AutoSave")));
        child<QSpinBox>(&d, "autosaveMinutes")->setValue(1);
        CHECK(opt::autosaveMinutes() == 1);
        // View: takes effect at once.
        child<QCheckBox>(&d, "reversePan")->setChecked(true);
        CHECK(dn::viewOptions().reversePan && opt::savedViewOptions().reversePan);
        child<QCheckBox>(&d, "reversePan")->setChecked(false);
        // Alerts: the fixed questions cannot be turned off.
        CHECK(!child<QCheckBox>(&d, "alert_closeUnsaved")->isEnabled() && child<QCheckBox>(&d, "alert_closeUnsaved")->isChecked());
        CHECK(child<QCheckBox>(&d, "alert_saveFailed")->isChecked() && !child<QCheckBox>(&d, "alert_openFailed")->isChecked());
    }

    // ---- Row 6: autosave writes into the autosave folder; the model's own file is not touched.
    const QString original = QDir(scratch.path()).filePath(QStringLiteral("model.3dm"));
    {
        dn::Document doc;
        CHECK(dn::write3dm(doc, original.toStdString()));
        const QDateTime before = QFileInfo(original).lastModified();
        const qint64 size = QFileInfo(original).size();
        doc.beginUndo("Line");
        doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(5, 5, 0)));
        doc.endUndo();
        const QString auto3dm = opt::autosavePath(QStringLiteral("model.3dm"), 1);
        CHECK(QFileInfo(auto3dm).path() == opt::autosaveFolder() && auto3dm != original);
        QDir().mkpath(opt::autosaveFolder());
        CHECK(dn::write3dm(doc, auto3dm.toStdString()) && opt::writeAutosaveInfo(auto3dm, original, QStringLiteral("model.3dm")));
        CHECK(QFileInfo::exists(auto3dm));
        CHECK(QFileInfo(original).lastModified() == before && QFileInfo(original).size() == size);
        dn::Document back;
        CHECK(dn::read3dm(back, auto3dm.toStdString()) && back.objects().size() == 1);
        // Still running (this process): not a leftover.
        CHECK(opt::leftoverAutosaves().isEmpty());

        // ---- Row 7: a process that ended without closing leaves it: offered back, newest first, with its own file.
        qint64 dead = 99999;
        while (opt::processRunning(dead)) --dead;
        const QString info = auto3dm.left(auto3dm.size() - 4) + QStringLiteral(".json");
        QFile f(info);
        CHECK(f.open(QIODevice::ReadOnly));
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        o.insert(QStringLiteral("pid"), double(dead));
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(o).toJson());
        f.close();
        const QList<opt::AutosaveEntry> left = opt::leftoverAutosaves();
        CHECK(left.size() == 1 && left.front().original == original && left.front().file == auto3dm && left.front().pid == dead);
        opt::removeAutosave(auto3dm);
        CHECK(!QFileInfo::exists(auto3dm) && !QFileInfo::exists(info) && opt::leftoverAutosaves().isEmpty());
    }

    // ---- Row 8: OptionsExport, change some, OptionsImport: back as exported. The last file is not exported; a setting
    // this DNURBS does not know is skipped and counted.
    {
        opt::setAutosave(true, 7, QString());
        opt::setAlertPopsUp(QStringLiteral("openFailed"), true);
        dn::ViewOptions vo;
        vo.zoomSpeed = 2.5;
        opt::saveViewOptions(vo);
        opt::setLastFile(original);
        const QString json = QDir(scratch.path()).filePath(QStringLiteral("settings.json"));
        int written = 0;
        CHECK(opt::exportOptions(json, nullptr, &written) && written >= 4);
        QFile f(json);
        CHECK(f.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        QJsonObject values = root.value(QStringLiteral("settings")).toObject();
        CHECK(root.value(QStringLiteral("format")).toString() == "DNURBS settings");
        CHECK(!values.contains(QStringLiteral("General/LastFile")) && values.contains(QStringLiteral("view/zoomSpeed")));
        values.insert(QStringLiteral("future/thing"), 3);
        root.insert(QStringLiteral("settings"), values);
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(root).toJson());
        f.close();

        opt::setAutosave(false, 30, QString());
        opt::setFolders(QStringLiteral("/somewhere"), QString(), QString());  // not set when exported: back to none
        opt::setAlertPopsUp(QStringLiteral("openFailed"), false);
        opt::saveViewOptions({});
        opt::ImportReport report;
        CHECK(opt::importOptions(json, report));
        CHECK(opt::autosaveOn() && opt::autosaveMinutes() == 7);
        CHECK(opt::alertPopsUp(QStringLiteral("openFailed")));
        CHECK(opt::savedViewOptions().zoomSpeed == 2.5);
        CHECK(opt::openFolder().isEmpty());
        CHECK(report.skipped == QStringList{QStringLiteral("future/thing")} && report.read == written);
        // Not a settings file: refused, nothing changed.
        QString error;
        CHECK(!opt::importOptions(original, report, &error) && !error.isEmpty());
    }

    // ---- Row 9: AlerterSettings: an alert turned off is only written on the command line.
    {
        int said = 0, popped = 0;
        auto say = [&](const QString&) { ++said; };
        auto pop = [&](const QString&) { ++popped; };
        opt::setAlertPopsUp(QStringLiteral("saveFailed"), true);
        opt::deliverAlert(QStringLiteral("saveFailed"), QStringLiteral("x"), say, pop);
        CHECK(said == 1 && popped == 1);
        opt::setAlertPopsUp(QStringLiteral("saveFailed"), false);
        opt::deliverAlert(QStringLiteral("saveFailed"), QStringLiteral("x"), say, pop);
        CHECK(said == 2 && popped == 1);
        opt::setAlertPopsUp(QStringLiteral("closeUnsaved"), false);  // a fixed one: still asks
        CHECK(opt::alertPopsUp(QStringLiteral("closeUnsaved")));
        // The Alerts page shows the choice.
        SettingsDialog d;
        CHECK(!child<QCheckBox>(&d, "alert_saveFailed")->isChecked());
    }
    QSettings().clear();
    qunsetenv("DNURBS_SETTINGS_DIR");
}

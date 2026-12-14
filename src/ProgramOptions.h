// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card document_settings (docs/commands/document_settings.md): the program's settings that Settings (Options) shows on
// its General, Files, View and Alerts pages, kept with QSettings; autosave's files and the recovery after a crash;
// OptionsExport / OptionsImport (the settings as a JSON file); AlerterSettings (which messages pop up).

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

#include "core/ViewOptions.h"

namespace dn::options {

// ---- General
enum class OpenAtStart { Nothing, LastFile };
OpenAtStart openAtStart();
void setOpenAtStart(OpenAtStart o);
QString lastFile();  // the model last opened or saved (not exported)
void setLastFile(const QString& path);
// Card UNDO1: the undo history's memory cap in MB (500 by default; 0: no limit), handed to dn::Document. applyUndo...
// puts the saved one into use (at start).
int undoMemoryLimitMb();
void setUndoMemoryLimitMb(int mb);
void applyUndoMemoryLimit();

// ---- Files
bool autosaveOn();             // on by default
int autosaveMinutes();         // 5 by default (1 ... 120)
QString autosaveFolder();      // the program's data folder's AutoSave by default
QString defaultAutosaveFolder();
void setAutosave(bool on, int minutes, const QString& folder);  // an empty folder: the default one
QString openFolder();          // Open's and Import's first folder (empty: the model's, or the system's)
QString saveFolder();          // Save As's first folder for a new model
QString templateFolder();
void setFolders(const QString& open, const QString& save, const QString& templates);
// Card DWG-A (docs/commands/dwg_import.md): where the user's ODA File Converter is (its .app or its program); empty: looked
// for in /Applications only.
QString odaConverterPath();
void setOdaConverterPath(const QString& path);

// ---- View: kept and handed to the viewports (dn::setViewOptions).
ViewOptions savedViewOptions();
void saveViewOptions(const ViewOptions& o);
void loadViewOptions();  // at start: the saved ones into use

// ---- Alerts (AlerterSettings). Each message DNURBS may pop up: whether it does (it always goes to the command line too).
// The fixed ones are questions that always ask (the box is ticked and cannot be cleared).
struct Alert {
    const char* id;
    const char* name;  // English; shown through qtr
    bool popupByDefault;
    bool fixed;
};
const std::vector<Alert>& alerts();
bool alertPopsUp(const QString& id);
void setAlertPopsUp(const QString& id, bool on);
// Says `text` on the command line, and pops it up too when its alert does.
void deliverAlert(const QString& id, const QString& text, const std::function<void(const QString&)>& say,
                  const std::function<void(const QString&)>& popUp);

// ---- OptionsExport / OptionsImport: the settings as JSON. Not the windows' places, saved window layouts or the last
// file. Reading: the settings DNURBS knows are set, and the known ones not in the file go back to their defaults (they
// were at them when it was written); others (another version's, a broken value) are skipped and counted.
struct ImportReport {
    int read = 0;
    QStringList skipped;
    bool interfaceFile = false;  // an ExportRuiFile file: only the interface's settings were replaced
};
bool exportOptions(const QString& path, QString* error = nullptr, int* written = nullptr);
bool importOptions(const QString& path, ImportReport& report, QString* error = nullptr);
// Whether a settings key goes in an export file.
bool exportable(const QString& key);
// ---- Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): ExportRuiFile. The interface's settings
// (hidden toolbars and panel buttons, macros, saved window layouts) in a file of their own ("DNURBS interface"), read back
// by importOptions, which then replaces those groups only.
bool interfaceKey(const QString& key);
bool exportInterface(const QString& path, QString* error = nullptr, int* written = nullptr);

// ---- Autosave: each window's model written every few minutes to the autosave folder (never over its own file), with a
// small JSON beside it naming the model's file and the process. Removed when the model is saved or closed; left behind
// when DNURBS ends without closing (a crash, a forced quit), and offered back at the next start.
struct AutosaveEntry {
    QString file;      // the autosaved .3dm
    QString original;  // the model's own file (empty: untitled)
    QString title;
    QDateTime saved;
    qint64 pid = 0;
};
// This window's autosave file (unique to this process and window number).
QString autosavePath(const QString& title, int windowNumber);
bool writeAutosaveInfo(const QString& file3dm, const QString& original, const QString& title);
void removeAutosave(const QString& file3dm);
// Autosaved models whose process is no longer running, newest first.
QList<AutosaveEntry> leftoverAutosaves();
bool processRunning(qint64 pid);

}  // namespace dn::options

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ProgramOptions.h"

#include "core/Document.h"  // card UNDO1

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#ifdef Q_OS_WIN
#include "core/WinPosix.h"
#endif

namespace dn::options {

namespace {
const QString kOpenAtStart = QStringLiteral("General/OpenAtStart");
const QString kLastFile = QStringLiteral("General/LastFile");
const QString kUndoMemory = QStringLiteral("General/UndoMemoryMB");  // card UNDO1
const QString kAutosave = QStringLiteral("files/autosave");
const QString kAutosaveMinutes = QStringLiteral("files/autosaveMinutes");
const QString kAutosaveFolder = QStringLiteral("files/autosaveFolder");
const QString kOpenFolder = QStringLiteral("files/openFolder");
const QString kSaveFolder = QStringLiteral("files/saveFolder");
const QString kTemplateFolder = QStringLiteral("files/templateFolder");
const QString kOdaConverter = QStringLiteral("files/odaConverter");  // card DWG-A
const QString kRotateSpeed = QStringLiteral("view/rotateSpeed");
const QString kZoomSpeed = QStringLiteral("view/zoomSpeed");
const QString kReverseWheel = QStringLiteral("view/reverseWheel");
const QString kReversePan = QStringLiteral("view/reversePan");

// QSettings' ini files give every value back as text: read booleans and numbers from either.
bool asBool(const QVariant& v, bool fallback)
{
    if (!v.isValid()) return fallback;
    if (v.typeId() == QMetaType::Bool) return v.toBool();
    const QString s = v.toString().trimmed().toLower();
    if (s == u"true" || s == u"1" || s == u"yes" || s == u"on") return true;
    if (s == u"false" || s == u"0" || s == u"no" || s == u"off") return false;
    return fallback;
}
double asDouble(const QVariant& v, double fallback)
{
    bool ok = false;
    const double d = v.toDouble(&ok);
    return ok && std::isfinite(d) ? d : fallback;
}
}  // namespace

// ---------------------------------------------------------------- General

OpenAtStart openAtStart()
{
    return QSettings().value(kOpenAtStart).toString() == u"LastFile" ? OpenAtStart::LastFile : OpenAtStart::Nothing;
}
void setOpenAtStart(OpenAtStart o)
{
    QSettings().setValue(kOpenAtStart, o == OpenAtStart::LastFile ? QStringLiteral("LastFile") : QStringLiteral("Nothing"));
}
QString lastFile() { return QSettings().value(kLastFile).toString(); }
void setLastFile(const QString& path) { QSettings().setValue(kLastFile, path); }

int undoMemoryLimitMb()
{
    return std::clamp(int(asDouble(QSettings().value(kUndoMemory), double(dn::Document::kDefaultUndoMemoryCap >> 20))), 0, 1 << 20);
}
void applyUndoMemoryLimit() { dn::Document::setUndoMemoryCap(size_t(undoMemoryLimitMb()) << 20); }
void setUndoMemoryLimitMb(int mb)
{
    QSettings().setValue(kUndoMemory, std::clamp(mb, 0, 1 << 20));
    applyUndoMemoryLimit();
}

// ---------------------------------------------------------------- Files

bool autosaveOn() { return asBool(QSettings().value(kAutosave), true); }
int autosaveMinutes() { return std::clamp(int(asDouble(QSettings().value(kAutosaveMinutes), 5)), 1, 120); }
QString defaultAutosaveFolder()
{
    // A run with its own settings folder (DNURBS_SETTINGS_DIR) keeps its autosaves there too.
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("AutoSave"));
}
QString autosaveFolder()
{
    const QString f = QSettings().value(kAutosaveFolder).toString();
    return f.isEmpty() ? defaultAutosaveFolder() : f;
}
void setAutosave(bool on, int minutes, const QString& folder)
{
    QSettings s;
    s.setValue(kAutosave, on);
    s.setValue(kAutosaveMinutes, std::clamp(minutes, 1, 120));
    if (folder.isEmpty() || QDir::cleanPath(folder) == QDir::cleanPath(defaultAutosaveFolder())) s.remove(kAutosaveFolder);
    else s.setValue(kAutosaveFolder, folder);
}
QString openFolder() { return QSettings().value(kOpenFolder).toString(); }
QString saveFolder() { return QSettings().value(kSaveFolder).toString(); }
QString templateFolder() { return QSettings().value(kTemplateFolder).toString(); }
QString odaConverterPath() { return QSettings().value(kOdaConverter).toString(); }
void setOdaConverterPath(const QString& path) { QSettings().setValue(kOdaConverter, path); }
void setFolders(const QString& open, const QString& save, const QString& templates)
{
    QSettings s;
    s.setValue(kOpenFolder, open);
    s.setValue(kSaveFolder, save);
    s.setValue(kTemplateFolder, templates);
}

// ---------------------------------------------------------------- View

ViewOptions savedViewOptions()
{
    QSettings s;
    ViewOptions o;
    o.rotateSpeed = std::clamp(asDouble(s.value(kRotateSpeed), 1.0), 0.1, 10.0);
    o.zoomSpeed = std::clamp(asDouble(s.value(kZoomSpeed), 1.0), 0.1, 10.0);
    o.reverseWheel = asBool(s.value(kReverseWheel), false);
    o.reversePan = asBool(s.value(kReversePan), false);
    return o;
}
void saveViewOptions(const ViewOptions& o)
{
    QSettings s;
    s.setValue(kRotateSpeed, o.rotateSpeed);
    s.setValue(kZoomSpeed, o.zoomSpeed);
    s.setValue(kReverseWheel, o.reverseWheel);
    s.setValue(kReversePan, o.reversePan);
    setViewOptions(o);
}
void loadViewOptions() { setViewOptions(savedViewOptions()); }

// ---------------------------------------------------------------- Alerts

const std::vector<Alert>& alerts()
{
    // Decision 6: only the ones that can lose work pop up by default.
    static const std::vector<Alert> list = {
        {"closeUnsaved", QT_TRANSLATE_NOOP("DNURBS", "Closing a model with unsaved changes"), true, true},
        {"overwriteFile", QT_TRANSLATE_NOOP("DNURBS", "Saving over an existing file"), true, true},
        {"saveFailed", QT_TRANSLATE_NOOP("DNURBS", "A model could not be saved"), true, false},
        {"autosaveFailed", QT_TRANSLATE_NOOP("DNURBS", "The automatic save could not be written"), true, false},
        {"openFailed", QT_TRANSLATE_NOOP("DNURBS", "A file could not be opened"), false, false},
        {"openProblems", QT_TRANSLATE_NOOP("DNURBS", "Objects skipped or not valid in a file opened"), false, false},
        {"optionsImport", QT_TRANSLATE_NOOP("DNURBS", "Settings skipped by OptionsImport"), false, false},
    };
    return list;
}

bool alertPopsUp(const QString& id)
{
    for (const Alert& a : alerts())
        if (id == QLatin1String(a.id)) return a.fixed || asBool(QSettings().value(QStringLiteral("alerts/") + id), a.popupByDefault);
    return false;
}

void setAlertPopsUp(const QString& id, bool on)
{
    for (const Alert& a : alerts())
        if (id == QLatin1String(a.id) && !a.fixed) {
            QSettings s;
            if (on == a.popupByDefault) s.remove(QStringLiteral("alerts/") + id);
            else s.setValue(QStringLiteral("alerts/") + id, on);
        }
}

void deliverAlert(const QString& id, const QString& text, const std::function<void(const QString&)>& say,
                  const std::function<void(const QString&)>& popUp)
{
    if (say) say(text);
    if (popUp && alertPopsUp(id)) popUp(text);
}

// ---------------------------------------------------------------- OptionsExport / OptionsImport

namespace {
const char* const kFormat = "DNURBS settings";

// The groups of settings DNURBS knows (others, from another version, are skipped on reading).
bool knownKey(const QString& key)
{
    static const QStringList groups = {
        QStringLiteral("General"),  QStringLiteral("modeling"), QStringLiteral("files"),    QStringLiteral("view"),
        QStringLiteral("alerts"),   QStringLiteral("osnap"),    QStringLiteral("ortho"),    QStringLiteral("gumball"),
        QStringLiteral("nudge"),    QStringLiteral("drag"),     QStringLiteral("soft"),     QStringLiteral("subd"),
        QStringLiteral("shadows"),  QStringLiteral("viewcapture"), QStringLiteral("selection"), QStringLiteral("grid"),
        QStringLiteral("snap"),
    };
    const qsizetype slash = key.indexOf(u'/');
    return slash > 0 && groups.contains(key.left(slash)) && slash + 1 < key.size();
}

// A JSON value for a setting (null: none, e.g. binary data).
QJsonValue jsonOf(const QVariant& v)
{
    switch (v.typeId()) {
    case QMetaType::Bool: return v.toBool();
    case QMetaType::Int:
    case QMetaType::LongLong:
    case QMetaType::UInt:
    case QMetaType::Double: return v.toDouble();
    case QMetaType::QString: return v.toString();
    case QMetaType::QStringList: return QJsonArray::fromStringList(v.toStringList());
    default: return QJsonValue(QJsonValue::Null);
    }
}

QVariant settingOf(const QJsonValue& v)
{
    if (v.isBool()) return v.toBool();
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (d == std::floor(d) && std::fabs(d) < 2e9) return int(d);
        return d;
    }
    if (v.isString()) return v.toString();
    if (v.isArray()) {
        QStringList list;
        for (const QJsonValue& e : v.toArray()) {
            if (!e.isString()) return {};
            list << e.toString();
        }
        return list;
    }
    return {};
}
}  // namespace

bool exportable(const QString& key)
{
    if (!knownKey(key)) return false;
    return key != kLastFile && !key.startsWith(QStringLiteral("window/")) && !key.startsWith(QStringLiteral("windowLayouts/"));
}

bool exportOptions(const QString& path, QString* error, int* written)
{
    QSettings s;
    QJsonObject values;
    for (const QString& key : s.allKeys()) {
        if (!exportable(key)) continue;
        const QJsonValue v = jsonOf(s.value(key));
        if (!v.isNull()) values.insert(key, v);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QString::fromLatin1(kFormat));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("application"), QCoreApplication::applicationVersion());
    root.insert(QStringLiteral("settings"), values);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    if (written) *written = int(values.size());
    return true;
}

namespace {
const char* const kInterfaceFormat = "DNURBS interface";
}

bool interfaceKey(const QString& key)
{
    static const QStringList groups = {QStringLiteral("toolbars"), QStringLiteral("panels"), QStringLiteral("macros"),
                                       QStringLiteral("windowLayouts")};
    const qsizetype slash = key.indexOf(u'/');
    return slash > 0 && groups.contains(key.left(slash)) && slash + 1 < key.size();
}

bool exportInterface(const QString& path, QString* error, int* written)
{
    QSettings s;
    QJsonObject values;
    for (const QString& key : s.allKeys()) {
        if (!interfaceKey(key)) continue;
        const QJsonValue v = jsonOf(s.value(key));
        if (!v.isNull()) values.insert(key, v);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QString::fromLatin1(kInterfaceFormat));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("application"), QCoreApplication::applicationVersion());
    root.insert(QStringLiteral("settings"), values);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    if (written) *written = int(values.size());
    return true;
}

bool importOptions(const QString& path, ImportReport& report, QString* error)
{
    report = {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
    const QJsonObject root = d.object();
    const QString format = root.value(QStringLiteral("format")).toString();
    report.interfaceFile = format == QLatin1String(kInterfaceFormat);  // ExportRuiFile's (scripting_extensions card)
    if (pe.error != QJsonParseError::NoError || (format != QLatin1String(kFormat) && !report.interfaceFile) ||
        !root.value(QStringLiteral("settings")).isObject()) {
        if (error) *error = pe.error != QJsonParseError::NoError ? pe.errorString() : QStringLiteral("not a Sophicfire settings file");
        return false;
    }
    QSettings s;
    const QJsonObject values = root.value(QStringLiteral("settings")).toObject();
    // The file holds every exported setting that was set: one set now and not in it was at its default then. An
    // interface file holds the interface's groups only, and only those are replaced.
    const auto belongs = [&report](const QString& key) { return report.interfaceFile ? interfaceKey(key) : exportable(key); };
    for (const QString& key : s.allKeys())
        if (belongs(key) && !values.contains(key)) s.remove(key);
    for (auto it = values.begin(); it != values.end(); ++it) {
        const QVariant v = settingOf(it.value());
        if (!belongs(it.key()) || !v.isValid()) {
            report.skipped << it.key();
            continue;
        }
        s.setValue(it.key(), v);
        ++report.read;
    }
    return true;
}

// ---------------------------------------------------------------- Autosave

QString autosavePath(const QString& title, int windowNumber)
{
    QString base = QFileInfo(title).completeBaseName();
    if (base.isEmpty()) base = QStringLiteral("Untitled");
    base.replace(QRegularExpression(QStringLiteral("[^\\w\\- ]")), QStringLiteral("_"));
    return QDir(autosaveFolder())
        .filePath(QStringLiteral("%1-%2-%3.3dm").arg(base).arg(QCoreApplication::applicationPid()).arg(windowNumber));
}

namespace {
QString infoPath(const QString& file3dm) { return file3dm.left(file3dm.size() - 4) + QStringLiteral(".json"); }
}  // namespace

bool writeAutosaveInfo(const QString& file3dm, const QString& original, const QString& title)
{
    QJsonObject o;
    o.insert(QStringLiteral("original"), original);
    o.insert(QStringLiteral("title"), title);
    o.insert(QStringLiteral("saved"), QDateTime::currentDateTime().toString(Qt::ISODate));
    o.insert(QStringLiteral("pid"), double(QCoreApplication::applicationPid()));
    QSaveFile f(infoPath(file3dm));
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return f.commit();
}

void removeAutosave(const QString& file3dm)
{
    if (file3dm.isEmpty()) return;
    QFile::remove(file3dm);
    QFile::remove(infoPath(file3dm));
}

bool processRunning(qint64 pid)
{
    if (pid <= 0) return false;
#ifdef Q_OS_WIN
    return winposix::kill(pid_t(pid), 0) == 0 || errno == EPERM;
#else
    return ::kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
}

QList<AutosaveEntry> leftoverAutosaves()
{
    QList<AutosaveEntry> list;
    const QDir dir(autosaveFolder());
    for (const QFileInfo& info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
        QFile f(info.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        AutosaveEntry e;
        e.file = info.path() + u'/' + info.completeBaseName() + QStringLiteral(".3dm");
        e.original = o.value(QStringLiteral("original")).toString();
        e.title = o.value(QStringLiteral("title")).toString();
        e.saved = QDateTime::fromString(o.value(QStringLiteral("saved")).toString(), Qt::ISODate);
        e.pid = qint64(o.value(QStringLiteral("pid")).toDouble());
        if (!QFileInfo::exists(e.file) || e.pid == QCoreApplication::applicationPid() || processRunning(e.pid)) continue;
        list << e;
    }
    std::sort(list.begin(), list.end(), [](const AutosaveEntry& a, const AutosaveEntry& b) { return a.saved > b.saved; });
    return list;
}

}  // namespace dn::options

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A (docs/commands/batch71_blender_unreal.md, "71A"): MCP's `export` tool on the window's side (cmd "export"):
//   export op=gltf|usd path=... [selection=[ids] | "selected" | "all"] [quality=coarse|medium|fine] [subd=cage|mesh]
//          [curves=true]
// It writes a file, so it needs the Full permission, and the user is asked once in Sophicfire (headless: only into the
// folders it was started with), as save_as is. The writing and the read-back check are core/SceneExport.h's.
// Card 71B: export op=live path=<folder> [format=usd|gltf] [selection= | layer=] turns the live sync folder on (Full, the
// user asked once), op=live_status reports it (any permission), op=live_off stops it (Full); the command area shows it
// with a Stop button while it is on, and a 100 ms timer writes each round (core/LiveExport.h).
#include <QGuiApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

#include "Language.h"
#include "MainWindow.h"
#include "core/CadExchange.h"
#include "core/IfcExchange.h"  // card IFC
#include "core/Import.h"
#include "core/LiveExport.h"  // card 71B
#include "core/SceneExport.h"

namespace {

QJsonObject failed(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)
QString tierWord(int t) { return t <= 0 ? QStringLiteral("Read") : t == 1 ? QStringLiteral("Modeling") : QStringLiteral("Full"); }

// The file the export writes: a whole path in a folder that is there; .glb (glTF) or .usda (USD) added when it has no
// ending. Empty and `why` when it cannot be used.
QString exportPath(const QJsonObject& req, QString* why)
{
    const QString op = req.value(QStringLiteral("op")).toString().toLower();
    if (op != u"gltf" && op != u"usd" && op != u"step" && op != u"iges" && op != u"ifc") {
        *why = QStringLiteral("export takes op=step (.step or .stp), op=iges (.igs or .iges), op=ifc (.ifc), op=gltf (.glb or .gltf) or op=usd (.usda or .usdz).");
        return {};
    }
    // Card STEP-IGES: the endings each format takes, the first added to a path with none.
    const QStringList endings = op == u"gltf" ? QStringList{QStringLiteral("glb"), QStringLiteral("gltf")}
                                : op == u"usd" ? QStringList{QStringLiteral("usda"), QStringLiteral("usdz")}
                                : op == u"step" ? QStringList{QStringLiteral("step"), QStringLiteral("stp")}
                                : op == u"ifc"  ? QStringList{QStringLiteral("ifc")}  // card IFC
                                                : QStringList{QStringLiteral("igs"), QStringLiteral("iges")};
    QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    QFileInfo fi(path);
    if (path.isEmpty() || !fi.isAbsolute()) {
        *why = QStringLiteral("export takes path, the file's whole path (\"/Users/me/out/scene.glb\"), not \"%1\".").arg(path);
        return {};
    }
    const QString ext = fi.suffix().toLower();
    if (ext.isEmpty()) path += QLatin1Char('.') + endings.front();
    else if (!endings.contains(ext)) {
        *why = endings.size() > 1 ? QStringLiteral("op=%1 writes .%2 or .%3, not .%4.").arg(op, endings[0], endings[1], ext)
                                  : QStringLiteral("op=%1 writes .%2, not .%3.").arg(op, endings[0], ext);
        return {};
    }
    fi = QFileInfo(path);
    if (!QFileInfo(fi.absolutePath()).isDir()) {
        *why = QStringLiteral("export: there is no folder %1.").arg(fi.absolutePath());
        return {};
    }
    if (fi.isDir()) {
        *why = QStringLiteral("export: %1 is a folder.").arg(path);
        return {};
    }
    return fi.absoluteFilePath();
}

// Card 71B: the live sync folder: a whole path, the folder there or its parent (it is made). Empty and `why` otherwise.
QString liveFolder(const QJsonObject& req, QString* why)
{
    QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    while (path.size() > 1 && path.endsWith(u'/')) path.chop(1);
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.isAbsolute()) {
        *why = QStringLiteral("export op=live takes path, the sync folder's whole path (\"/Users/me/sync\"), not \"%1\".").arg(path);
        return {};
    }
    if (fi.exists() && !fi.isDir()) {
        *why = QStringLiteral("export op=live: %1 is a file; give a folder.").arg(path);
        return {};
    }
    if (!fi.exists() && !QFileInfo(fi.absolutePath()).isDir()) {
        *why = QStringLiteral("export op=live: there is no folder %1 to make %2 in.").arg(fi.absolutePath(), fi.fileName());
        return {};
    }
    return QDir::cleanPath(fi.absoluteFilePath());
}

}  // namespace

std::vector<dn::ObjectId> MainWindow::mcpExportIds(const QJsonObject& req, QString* why) const
{
    const QJsonValue sel = req.value(QStringLiteral("selection"));
    std::vector<dn::ObjectId> ids;
    if (sel.isArray()) {
        for (const auto& v : sel.toArray()) {
            const dn::ObjectId id = dn::ObjectId(v.toDouble());
            if (!m_doc.find(id)) {
                *why = QStringLiteral("export: there is no object %1 (get_scene lists them).").arg(qint64(id));
                return {};
            }
            ids.push_back(id);
        }
    } else {
        const QString s = sel.toString(QStringLiteral("selected")).toLower();
        if (s == u"all" || s == u"shown") ids = dn::shownObjects(m_doc);
        else if (s == u"selected") ids = m_doc.selected();
        else {
            *why = QStringLiteral("export: selection is a list of ids, \"selected\" (the default) or \"all\" (every shown object).");
            return {};
        }
    }
    if (ids.empty())
        *why = QStringLiteral("export: nothing to export (the selection is empty): give selection=[ids], select them first, or selection=\"all\".");
    return ids;
}

std::optional<QJsonObject> MainWindow::mcpExportGate(const QJsonObject& req, int tier)
{
    // Card 71B: live sync. Its status is read at any permission; turning it on writes files (Full, the user asked once),
    // turning it off needs Full too (no question: it only stops writing).
    const QString op = req.value(QStringLiteral("op")).toString().toLower();
    if (op == u"live_status") return std::nullopt;
    if (op == u"live_off" && tier >= 2) return std::nullopt;
    if (op == u"live" && tier >= 2) {
        QString why;
        const QString folder = liveFolder(req, &why);
        if (folder.isEmpty()) return failed(why);
        const QString said = QStringLiteral("LiveExport %1").arg(folder);
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: %1").arg(said);
        const bool allowed = mcpAsk(qtr("AI wants to keep a folder in step"),
                                    qtr("An AI client connected through MCP wants to turn live sync on: objects written to this folder now, and "
                                        "again within a second whenever they change, until it is turned off. Allow it?"),
                                    folder, said);
        if (allowed) m_mcpFileAsk = QStringLiteral("the user allowed: %1").arg(said);
        else if (m_mcpAskTimedOut)
            m_mcpFileAsk = QStringLiteral("nobody answered within %1 s, not allowed (the user must confirm it in Sophicfire): %2").arg(m_mcpAskTimedOut).arg(said);
        else m_mcpFileAsk = QStringLiteral("the user did not allow: %1").arg(said);
        if (!allowed) return failed(mcpRefused(QStringLiteral("The user did not allow live sync into %1.").arg(folder)));
        return std::nullopt;
    }
    if (tier < 2)
        return failed(QStringLiteral("export writes a file: Sophicfire gives this MCP client %1 permission; it needs Full (the user can change it in "
                                     "Sophicfire: Tools > MCP Permissions).").arg(tierWord(tier)));
    QString why;
    const QString path = exportPath(req, &why);
    if (path.isEmpty()) return failed(why);
    const std::vector<dn::ObjectId> ids = mcpExportIds(req, &why);
    if (ids.empty()) return failed(why);
    const QString said = QStringLiteral("Export %1").arg(path);
    m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: %1").arg(said);
    const bool allowed = mcpAskWrite(qtr("AI wants to export a file"),
                                (QFileInfo::exists(path) ? qtr("An AI client connected through MCP wants to export %1 objects to this file, replacing the "
                                                               "file there. Allow it?")
                                                         : qtr("An AI client connected through MCP wants to export %1 objects to this file. Allow it?"))
                                    .arg(ids.size()),
                                path, said);
    if (allowed) m_mcpFileAsk = QStringLiteral("the user allowed: %1").arg(said);
    else if (m_mcpAskTimedOut)
        m_mcpFileAsk = QStringLiteral("nobody answered within %1 s, not allowed (the user must confirm it in Sophicfire): %2").arg(m_mcpAskTimedOut).arg(said);
    else m_mcpFileAsk = QStringLiteral("the user did not allow: %1").arg(said);
    if (!allowed) return failed(mcpRefused(QStringLiteral("The user did not allow exporting to %1.").arg(path)));
    return std::nullopt;
}

QJsonObject MainWindow::mcpExportRequest(const QJsonObject& req)
{
    if (req.value(QStringLiteral("op")).toString().toLower().startsWith(QStringLiteral("live"))) return mcpLiveExportRequest(req);  // card 71B
    QString why;
    const QString path = exportPath(req, &why);
    if (path.isEmpty()) return failed(why);
    const std::vector<dn::ObjectId> ids = mcpExportIds(req, &why);
    if (ids.empty()) return failed(why);
    // Card STEP-IGES (docs/commands/step_iges.md): exact surfaces for CAD and manufacturing, read back and compared.
    if (const QString op = req.value(QStringLiteral("op")).toString().toLower(); op == u"step" || op == u"iges") {
        if (!dn::cadExchangeAvailable()) return failed(QStringLiteral("export op=%1 needs OCCT's STEP and IGES libraries, which this build of Sophicfire does not have.").arg(op));
        const QString schema = req.value(QStringLiteral("schema")).toString(QStringLiteral("AP214")).toUpper();
        if (op == u"step" && schema != u"AP214" && schema != u"AP242" && schema != u"AP203")
            return failed(QStringLiteral("export op=step takes schema=AP214 (the default), AP242 or AP203, not \"%1\".").arg(schema));
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const dn::CadExportResult r = dn::exportCad(m_doc, ids, path.toStdString(), op == u"step" ? schema.toStdString() : std::string("AP214"));
        QGuiApplication::restoreOverrideCursor();
        say(QStringLiteral("[AI] ") + QString::fromStdString(r.report));
        if (!r.ok) return failed(QString::fromStdString(r.report));
        QJsonArray diffs;
        for (const auto& d : r.differences) diffs.append(QString::fromStdString(d));
        return {{"ok", true},
                {"cad", true},
                {"path", path},
                {"objects", r.objects},
                {"closed", r.closed},
                {"open", r.open},
                {"curves", r.curves},
                {"points", r.points},
                {"left_out", r.leftOut},
                {"bytes", qint64(r.bytes)},
                {"seconds", r.seconds},
                {"checked", r.checked},
                {"differences", diffs},
                {"report", QString::fromStdString(r.report)}};
    }
    const QString q = req.value(QStringLiteral("quality")).toString(QStringLiteral("medium")).toLower();
    // Card IFC (docs/commands/ifc.md): a building's elements for BIM programs, read back and compared.
    if (req.value(QStringLiteral("op")).toString().toLower() == u"ifc") {
        dn::IfcWriteOptions o;
        o.schema = req.value(QStringLiteral("schema")).toString(QStringLiteral("IFC4")).toUpper().toStdString();
        o.quality = q.startsWith(u'c') ? 0 : q.startsWith(u'f') ? 2 : 1;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const dn::IfcExportResult r = dn::exportIfc(m_doc, ids, path.toStdString(), o);
        QGuiApplication::restoreOverrideCursor();
        say(QStringLiteral("[AI] ") + QString::fromStdString(r.report));
        if (!r.ok) return failed(QString::fromStdString(r.report));
        QJsonArray diffs, storeys;
        for (const auto& d : r.differences) diffs.append(QString::fromStdString(d));
        for (const auto& s : r.storeyList) storeys.append(QJsonObject{{"name", QString::fromStdString(s.name)}, {"elevation", s.elevation}});
        QJsonObject classes;
        for (const auto& [cls, n] : r.classes) classes[QString::fromStdString(cls)] = n;
        return {{"ok", true},
                {"ifc", true},
                {"path", path},
                {"schema", QString::fromStdString(r.schema)},
                {"objects", r.objects},
                {"elements", r.elements},
                {"classes", classes},
                {"storeys", storeys},
                {"exact", r.exact},
                {"as_triangles", r.faceted},
                {"meshes", r.meshes},
                {"left_out", r.leftOut},
                {"assemblies", r.assemblies},  // block instances written as IfcElementAssembly, and the parts in them
                {"parts", r.parts},
                {"shared_bodies", r.sharedBodies},  // bodies of blocks in the file once, used by several instances
                {"bytes", qint64(r.bytes)},
                {"seconds", r.seconds},
                {"checked", r.checked},
                {"differences", diffs},
                {"report", QString::fromStdString(r.report)}};
    }
    dn::SceneExportOptions o;
    o.quality = q.startsWith(u'c') ? 0 : q.startsWith(u'f') ? 2 : 1;
    o.subdCage = !req.value(QStringLiteral("subd")).toString(QStringLiteral("cage")).toLower().startsWith(u'm');
    o.curves = req.value(QStringLiteral("curves")).toBool(false);
    o.textures = req.value(QStringLiteral("textures")).toBool(true);  // card UVMAT
    o.docFolder = documentFolder().toStdString();
    const dn::SceneExportResult r = dn::exportScene(m_doc, ids, path.toStdString(), o);
    say(QStringLiteral("[AI] ") + QString::fromStdString(r.report));
    if (!r.ok) return failed(QString::fromStdString(r.report));
    QJsonArray diffs;
    for (const auto& d : r.differences) diffs.append(QString::fromStdString(d));
    QJsonArray notes;  // card UVMAT: images left out and why
    for (const auto& n : r.notes) notes.append(QString::fromStdString(n));
    return {{"ok", true},
            {"path", path},
            {"objects", r.objects},
            {"skipped", r.skipped},
            {"meshes", r.meshNodes},
            {"uv_meshes", r.uvMeshes},
            {"images", r.images},
            {"notes", notes},
            {"instances", r.instances},
            {"shared", r.sharedMeshes},
            {"triangles", qint64(r.triangles)},
            {"bytes", qint64(r.bytes)},
            {"seconds", r.seconds},
            {"check_seconds", r.checkSeconds},
            {"checked_with", QString::fromStdString(r.checkedWith)},
            {"differences", diffs},
            {"report", QString::fromStdString(r.report)}};
}

// ---------------------------------------------------------------------------------------------- card 71B: live sync
namespace {

QJsonObject liveJson(const dn::LiveExport& le, bool withCheck)
{
    const dn::LiveSyncRound& r = le.lastRound();
    QJsonObject j{{"ok", true}, {"on", le.on()}, {"status", QString::fromStdString(le.status())}};
    if (!le.on()) return j;
    const auto& s = le.settings();
    QJsonArray files;
    for (const auto& f : r.files) files.append(QString::fromStdString(f));
    j["folder"] = QString::fromStdString(s.folder);
    j["format"] = s.usd ? QStringLiteral("usd") : QStringLiteral("gltf");
    j["root"] = QString::fromStdString(le.rootFile());
    j["manifest"] = QString::fromStdString(le.manifestFile());
    j["scope"] = s.scope == dn::LiveScope::Selected ? QStringLiteral("selected")
                 : s.scope == dn::LiveScope::All     ? QStringLiteral("all")
                                                     : QStringLiteral("layer ") + QString::fromStdString(s.layer);
    j["objects"] = le.objects();
    j["rounds"] = double(le.rounds());
    j["files_written"] = double(le.filesWritten());
    j["last_round"] = QJsonObject{{"written", r.written}, {"removed", r.removed}, {"root_written", r.rootWritten}, {"ms", r.seconds * 1000}, {"files", files}};
    if (withCheck) {
        QJsonArray d;
        for (const auto& x : le.check()) d.append(QString::fromStdString(x));
        j["differences"] = d;
    }
    return j;
}

}  // namespace

QJsonObject MainWindow::mcpLiveExportRequest(const QJsonObject& req)
{
    dn::LiveExport& le = dn::liveExportOf(m_doc);
    const QString op = req.value(QStringLiteral("op")).toString().toLower();
    if (op == u"live_status") return liveJson(le, true);
    if (op == u"live_off") {
        const bool was = le.on();
        const QString folder = QString::fromStdString(le.settings().folder);
        le.stop();
        say(QStringLiteral("[AI] ") + (was ? qtr("Live sync off: nothing more is written to %1 (its files stay).").arg(folder) : qtr("Live sync was not on.")));
        QJsonObject j = liveJson(le, false);
        j["was_on"] = was;
        return j;
    }
    if (op != u"live") return failed(QStringLiteral("export takes op=gltf, usd, live, live_status or live_off."));
    QString why;
    const QString folder = liveFolder(req, &why);
    if (folder.isEmpty()) return failed(why);
    dn::LiveExportSettings s;
    s.folder = folder.toStdString();
    const QString fmt = req.value(QStringLiteral("format")).toString(QStringLiteral("usd")).toLower();
    if (fmt != u"usd" && fmt != u"gltf" && fmt != u"usda" && fmt != u"glb") return failed(QStringLiteral("export op=live takes format=usd (the default) or gltf."));
    s.usd = fmt.startsWith(u'u');
    const QString q = req.value(QStringLiteral("quality")).toString(QStringLiteral("medium")).toLower();
    s.exportOptions.quality = q.startsWith(u'c') ? 0 : q.startsWith(u'f') ? 2 : 1;
    s.exportOptions.subdCage = !req.value(QStringLiteral("subd")).toString(QStringLiteral("cage")).toLower().startsWith(u'm');
    s.exportOptions.curves = req.value(QStringLiteral("curves")).toBool(false);
    const QString layer = req.value(QStringLiteral("layer")).toString();
    const QJsonValue sel = req.value(QStringLiteral("selection"));
    if (!layer.isEmpty()) {
        s.scope = dn::LiveScope::Layer;
        s.layer = layer.toStdString();
    } else if (sel.isString() && (sel.toString().toLower() == u"all" || sel.toString().toLower() == u"shown"))
        s.scope = dn::LiveScope::All;
    else {
        s.scope = dn::LiveScope::Selected;
        s.ids = mcpExportIds(req, &why);
        if (s.ids.empty()) return failed(why.replace(QStringLiteral("export:"), QStringLiteral("export op=live:")));
    }
    std::string w;
    if (!le.start(m_doc, s, w)) return failed(QString::fromStdString(w));
    say(QStringLiteral("[AI] ") + QString::fromStdString(le.status()));
    QJsonObject j = liveJson(le, true);
    j["report"] = QString::fromStdString(le.status()) +
                  (s.usd ? QStringLiteral(" Unreal: open %1 in its USD Stage; Blender: File > Import > Universal Scene Description.").arg(QString::fromStdString(le.rootFile()))
                         : QStringLiteral(" Blender or Unreal: import the .glb files in %1/objects.").arg(folder));
    return j;
}

void MainWindow::installLiveExport()
{
    // The status line and its Stop button, shown while live sync is on.
    auto* box = new QWidget(statusBar());
    box->setObjectName(QStringLiteral("liveExportStatus"));
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(4);
    auto* label = new QLabel(box);
    label->setObjectName(QStringLiteral("liveExportLabel"));
    auto* stop = new QToolButton(box);
    stop->setObjectName(QStringLiteral("liveExportStop"));
    stop->setText(qtr("Stop sync"));
    stop->setAutoRaise(true);
    row->addWidget(label);
    row->addWidget(stop);
    box->setToolTip(qtr("Live sync (LiveExport) keeps this folder in step for Blender and Unreal: each change is written within a second. "
                        "Stop sync turns it off; the files stay."));
    // In the command area's row, beside the command line (the status bar is full of switches already; 71C's panel sits at
    // the row's right end); the status bar when there is no such row.
    QWidget* area = m_prompt ? m_prompt->parentWidget() : nullptr;
    if (auto* cmdRow = area ? qobject_cast<QHBoxLayout*>(area->layout()) : nullptr) {
        box->setParent(area);
        cmdRow->addWidget(box, 0, Qt::AlignTop);
    } else
        statusBar()->addPermanentWidget(box);
    box->hide();
    connect(stop, &QToolButton::clicked, this, [this] {
        dn::LiveExport& le = dn::liveExportOf(m_doc);
        if (!le.on()) return;
        const QString folder = QString::fromStdString(le.settings().folder);
        le.stop();
        say(qtr("Live sync off: nothing more is written to %1 (its files stay).").arg(folder));
    });
    // Forgotten with the window (only the document's address is used then).
    const dn::Document* doc = &m_doc;
    connect(box, &QObject::destroyed, [doc] { dn::forgetLiveExport(doc); });
    // Each round written as changes settle (core/LiveExport.h: 150 ms after the last change, 500 ms at most).
    auto* timer = new QTimer(this);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [this, box, label] {
        dn::LiveExport& le = dn::liveExportOf(m_doc);
        if (!le.on()) {
            if (box->isVisible()) box->hide();
            return;
        }
        le.tick(m_doc);
        if (!le.on()) return;
        const auto& s = le.settings();
        // A long folder name is shortened (the tooltip has the whole path): this never takes the command line's room.
        const QFontMetrics fm = label->fontMetrics();
        const QString folder = fm.elidedText(QFileInfo(QString::fromStdString(s.folder)).fileName(), Qt::ElideMiddle, fm.averageCharWidth() * 24);
        const QString settled = qtr("Live sync: %1 to %2, %3 objects")
                                    .arg(s.usd ? QStringLiteral("USD") : QStringLiteral("glTF"), folder)
                                    .arg(le.objects());
        const QString working = settled + QStringLiteral(" …");
        const QString text = le.waiting() ? working : settled;
        if (label->text() != text) {
            label->setText(text);
            // One width for both texts, measured from the words: the label's sizeHint() already holds its least width, so
            // adding to that made it wider at every change until it pushed the whole window apart.
            label->setFixedWidth(fm.horizontalAdvance(working) + 4);
        }
        const QString tip = QString::fromStdString(le.status());
        if (label->toolTip() != tip) label->setToolTip(tip);
        if (!box->isVisible()) box->show();
    });
    timer->start();
}

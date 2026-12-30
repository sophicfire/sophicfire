// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 55 (docs/commands/batch55_plan.md): the window's side of MCP's design_loop (cmd design_loop). The bridge
// (McpDesignLoop.cpp) builds each variant inside a dry-run plan; while the variant stands in that copy it asks here:
//   {op: "begin", name}                       a sweep's drawings forgotten (a new sweep of that name)
//   {op: "measure", name, id, made, draw, metrics, sun}
//                                             the variant's numbers (core/DesignLoop.h) and its tile kept for the sheet
//   {op: "clear", name}                       a sweep's drawings forgotten ("" or none: every sweep's)
// The tiles' geometry is shared with the copy, so it outlives it. The answers are English, for the AI client.
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <map>

#ifdef Q_OS_WIN
#include "core/WinPosix.h"
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#else
#include "core/Interrupt.h"
#endif

#include "DiagramPaint.h"
#include "MainWindow.h"
#include "core/DesignLoop.h"
#include "core/DesignOptions.h"
#include "core/NamedItems.h"

namespace {

// The process's resident memory, in MB (the timings' companion in the answers).
double residentMegabytes()
{
#ifdef Q_OS_WIN
    return dn::winposix::residentBytes() / (1024.0 * 1024.0);
#elif defined(Q_OS_LINUX)
    return dn::processMemoryMB();
#else
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return double(info.resident_size) / (1024.0 * 1024.0);
#endif
}

namespace dl = dn::designloop;

QString q(const std::string& s) { return QString::fromStdString(s); }

struct Captured {
    dn::DiagramStep step;
    double ground = 0;
    bool hasGround = false;
};
// sweep name -> variant id -> its tile
std::map<std::string, std::map<int, Captured>>& captured()
{
    static std::map<std::string, std::map<int, Captured>> c;
    return c;
}

}  // namespace

QJsonObject MainWindow::designLoopControl(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString();
    const std::string name = req.value(QStringLiteral("name")).toString().toStdString();
    if (op == u"begin") {
        captured()[name].clear();
        return {{"ok", true}};
    }
    if (op == u"clear") {
        if (name.empty()) captured().clear();
        else captured().erase(name);
        return {{"ok", true}};
    }
    if (op == u"measure") {
        QElapsedTimer t;
        t.start();
        std::vector<dn::ObjectId> made;
        for (const auto& v : req.value(QStringLiteral("made")).toArray()) made.push_back(dn::ObjectId(v.toDouble()));
        std::vector<std::string> wanted;
        for (const auto& v : req.value(QStringLiteral("metrics")).toArray()) wanted.push_back(v.toString().toStdString());
        dl::SunOptions sun;
        std::string why;
        const auto sunJson = dn::json::parse(QJsonDocument(req.value(QStringLiteral("sun")).toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (req.value(QStringLiteral("sun")).isObject() && sunJson && !dl::parseSun(*sunJson, sun, &why)) return fail(q(why));
        std::vector<std::string> notes;
        QJsonObject numbers;
        for (const auto& [k, v] : dl::measure(m_doc, made, wanted, sun, &notes)) numbers[q(k)] = v;
        QJsonArray noteList;
        for (const auto& n : notes) noteList.append(q(n));
        QJsonArray masses;
        for (dn::ObjectId id : dl::madeMasses(m_doc, made)) masses.append(qint64(id));
        const double measured = t.elapsed() / 1000.0;
        t.restart();
        const std::string draw = req.value(QStringLiteral("draw")).toString(QStringLiteral("building")).toStdString();
        if (req.value(QStringLiteral("capture")).toBool(true)) {
            Captured c;
            c.step = dl::capture(m_doc, made, draw);
            ON_BoundingBox box;
            for (const auto& o : c.step.objects)
                if (o.geometry) box.Union(o.geometry->BoundingBox());
            if (box.IsValid()) c.ground = box.m_min.z, c.hasGround = true;
            captured()[name][req.value(QStringLiteral("id")).toInt()] = std::move(c);
        }
        return {{"ok", true}, {"metrics", numbers}, {"masses", masses}, {"notes", noteList}, {"seconds", measured}, {"capture_seconds", t.elapsed() / 1000.0}};
    }
    if (op == u"sheet") {  // 55C: the contact sheet, the tiles in the order given with the bridge's titles and captions
        QElapsedTimer t;
        t.start();
        const auto sw = captured().find(name);
        if (sw == captured().end()) return fail(QStringLiteral("No drawings of sweep %1 (op=sweep draws them; they last while Sophicfire runs).").arg(q(name)));
        const QJsonArray ids = req.value(QStringLiteral("ids")).toArray();
        const QJsonArray titles = req.value(QStringLiteral("titles")).toArray(), captions = req.value(QStringLiteral("captions")).toArray();
        std::vector<dn::DiagramStep> tiles;
        for (qsizetype i = 0; i < ids.size(); ++i) {
            const auto c = sw->second.find(ids.at(i).toInt());
            if (c == sw->second.end()) continue;
            dn::DiagramStep s = c->second.step;
            s.title = titles.at(i).toString().toStdString();
            s.caption = captions.at(i).toString().toStdString();
            tiles.push_back(std::move(s));
        }
        if (tiles.empty()) return fail(QStringLiteral("None of those variants has a drawing."));
        dn::DiagramRequest rq = dl::sheetRequest(std::move(tiles), ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters),
                                                 req.value(QStringLiteral("view")).toString() == u"plan", req.value(QStringLiteral("columns")).toInt(0));
        const QString style = req.value(QStringLiteral("style")).toString();
        if (!style.isEmpty()) {
            rq.style = dn::findDiagramStyle(style.toStdString());
            if (!rq.style) return fail(QStringLiteral("No diagram style %1.").arg(style));
        }
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        loadDiagramFonts();
        QJsonObject o{{"ok", true}, {"tiles", int(sh.tiles.size())}};
        const QString path = req.value(QStringLiteral("export")).toString();
        if (!path.isEmpty()) {
            QString why;
            if (!writeDiagramFile(sh, path, &why)) return fail(why);
            o["exported"] = path;
        }
        const QImage img = diagramImage(sh, std::clamp(1400.0 / std::max(1.0, sh.width), 0.5, 2.0));
        if (req.value(QStringLiteral("image")).toBool(true)) {
            QByteArray bytes;
            QBuffer buf(&bytes);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            o["png"] = QString::fromLatin1(bytes.toBase64());
        }
        o["width"] = img.width(), o["height"] = img.height();
        o["seconds"] = t.elapsed() / 1000.0;
        o["rss_mb"] = residentMegabytes();
        return o;
    }
    if (op == u"record") {  // 55D: a sweep's record into the document (undoable)
        const auto rec = dn::json::parse(QJsonDocument(req.value(QStringLiteral("record")).toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!rec || rec->str("name").empty()) return fail(QStringLiteral("record: a record with its name."));
        bool found = false;
        const std::string text = dn::documentTextValue(m_doc, dl::kRecordKey, &found);
        m_doc.changeDocumentText(dl::kRecordKey, dl::withRecord(found ? text : std::string(), *rec), "[AI] design loop record");
        for (const auto& r : dl::records(m_doc))
            if (r.str("name") == rec->str("name"))
                return {{"ok", true}, {"record", QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(r))).object()}};
        return fail(QStringLiteral("The record could not be kept."));
    }
    if (op == u"records") {
        QJsonArray list;
        for (const auto& r : dl::records(m_doc)) list.append(QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(r))).object());
        return {{"ok", true}, {"records", list}};
    }
    if (op == u"write") {  // 55C / 55D: the table (CSV, Markdown) or the report written where the AI said
        const QString path = req.value(QStringLiteral("export")).toString();
        if (path.isEmpty() || !QDir::isAbsolutePath(path)) return fail(QStringLiteral("export is a full path."));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return fail(QStringLiteral("Could not write %1.").arg(path));
        f.write(req.value(QStringLiteral("text")).toString().toUtf8());
        return {{"ok", true}, {"exported", path}};
    }
    if (op == u"note") {  // 55D: a design option's note (the variant's values and score)
        namespace op5 = dn::options;
        op5::Set s = op5::read(m_doc);
        const int g = s.find(req.value(QStringLiteral("group")).toString().toStdString());
        if (g < 0) return fail(QStringLiteral("No design option group %1.").arg(req.value(QStringLiteral("group")).toString()));
        const int o = s.groups[size_t(g)].find(req.value(QStringLiteral("option")).toString().toStdString());
        if (o < 0) return fail(QStringLiteral("No option %1.").arg(req.value(QStringLiteral("option")).toString()));
        s.groups[size_t(g)].options[size_t(o)].note = req.value(QStringLiteral("note")).toString().toStdString();
        op5::store(m_doc, s, "[AI] design loop note");
        return {{"ok", true}};
    }
    return fail(QStringLiteral("design_loop: op is begin, measure, clear, sheet, record, records or note."));
}

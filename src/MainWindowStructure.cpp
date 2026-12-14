// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C (docs/commands/batch52_structure.md, "52C" item 5): structure layouts follow their form. Every change of the
// document restarts a one-second timer; when it runs out with no command running, the StructureLayout runs whose form
// changed are drawn again with the options they were made with, joined to the latest undo step (one undo takes the
// form's change and the structure that followed it). A second of no changes, not every step: the batch-51 rule for
// live views, so dragging a form does not redraw its structure at every move.
#include <QBuffer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include "MainWindow.h"
#include "DiagramPaint.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureTool.h"  // card 52E
#include "core/arch/MassBuilding.h"  // card 59C

void MainWindow::structureDocChanged()
{
    if (m_loading) return;
    if (!m_structureIdle) {
        m_structureIdle = new QTimer(this);
        m_structureIdle->setSingleShot(true);
        m_structureIdle->setInterval(1000);
        connect(m_structureIdle, &QTimer::timeout, this, &MainWindow::structureIdle);
    }
    m_structureIdle->start();  // a second after the last change
}

void MainWindow::structureIdle()
{
    if (m_runner.active() || m_doc.recording()) {
        m_structureIdle->start();
        return;
    }
    // Card 59C: BuildingFromMass's buildings follow their masses the same way (before the structure, which reads the floors).
    if (!dn::arch::massbuilding::stale(m_doc).empty()) {
        std::string said;
        m_doc.joinLastUndo("BuildingFromMass (follows the mass)", [&] { dn::arch::massbuilding::refresh(m_doc, &said); });
        if (!said.empty()) say(QString::fromStdString(said).trimmed());
    }
    if (dn::structure::staleLayouts(m_doc).empty()) return;
    std::string said;
    m_doc.joinLastUndo("StructureLayout (follows the form)", [&] { dn::structure::refreshLayouts(m_doc, &said); });
    if (!said.empty()) say(QString::fromStdString(said).trimmed());
}

// ---------------------------------------------------------------- card 52E: MCP's structure tool (cmd struct_system)
// The work is core/StructureTool.h's; here: the request read, the undo step around what changes the document, the
// diagram written to a file or answered as a picture.
QJsonObject MainWindow::mcpStructSystemRequest(const QJsonObject& req)
{
    auto failed = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    namespace st = dn::structure;
    st::ToolRequest rq;
    rq.op = req.value(QStringLiteral("op")).toString(QStringLiteral("suggest")).toStdString();
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) rq.ids.push_back(dn::ObjectId(v.toInteger()));
    rq.system = req.value(QStringLiteral("system")).toString().toStdString();
    for (const auto& v : req.value(QStringLiteral("systems")).toArray()) rq.systems.push_back(v.toString().toStdString());
    if (req.value(QStringLiteral("ground")).isDouble()) rq.ground = req.value(QStringLiteral("ground")).toDouble();
    for (const auto& v : req.value(QStringLiteral("supports")).toArray()) {
        const QJsonArray p = v.toArray();
        if (p.size() >= 2) rq.supports.push_back(ON_3dPoint(p.at(0).toDouble(), p.at(1).toDouble(), p.size() > 2 ? p.at(2).toDouble() : 0));
    }
    rq.use = req.value(QStringLiteral("use")).toString().toStdString();
    rq.material = req.value(QStringLiteral("material")).toString().toStdString();
    if (rq.material == "default") rq.material.clear();
    rq.grid = req.value(QStringLiteral("grid")).toString().toStdString();
    rq.spacing = req.value(QStringLiteral("spacing")).toDouble(0);
    rq.storeys = req.value(QStringLiteral("storeys")).toInt(0);
    rq.direction = req.value(QStringLiteral("direction")).toString(QStringLiteral("auto")).toStdString();
    rq.count = req.value(QStringLiteral("count")).toInt(3);
    rq.deviation = req.value(QStringLiteral("deviation")).toBool(true);
    rq.density = req.value(QStringLiteral("density")).toInt(0);
    rq.mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("auto")).toStdString();
    rq.draw = req.value(QStringLiteral("draw")).toBool(false);
    rq.solids = req.value(QStringLiteral("solids")).toBool(true);
    rq.live = req.value(QStringLiteral("live")).toBool(true);
    rq.kind = req.value(QStringLiteral("kind")).toString(QStringLiteral("steps")).toStdString();
    rq.zh = req.value(QStringLiteral("zh")).toBool(false);
    rq.flow = req.value(QStringLiteral("flow")).toBool(true);
    const bool ai = req.value(QStringLiteral("via")).toString() == u"mcp";
    const QString path = req.value(QStringLiteral("path")).toString();
    if (!path.isEmpty()) {
        const QString ext = QFileInfo(path).suffix().toLower();
        if (rq.op != "diagram" && rq.op != "compare") return failed(QStringLiteral("structure: path= is for op=diagram or op=compare"));
        if (ext != u"png" && ext != u"svg" && ext != u"pdf") return failed(QStringLiteral("structure op=diagram: the path ends in .png, .svg or .pdf"));
    }
    rq.picture = !path.isEmpty() || req.value(QStringLiteral("image")).toBool();
    const bool changes = rq.op == "layout" || (rq.op == "compare" && rq.draw);
    if (changes) m_doc.beginUndo(ai ? "[AI] structure " + rq.op : "structure " + rq.op);
    const st::ToolAnswer a = st::structureTool(m_doc, rq);
    if (changes) m_doc.endUndo();
    if (!a.ok) return failed(QString::fromStdString(a.error));
    QJsonObject out{{"ok", true}, {"text", QString::fromStdString(a.text)}};
    out["data"] = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(a.data))).object();
    if (a.sheet) {
        if (!path.isEmpty()) {
            QString why;
            if (!writeDiagramFile(*a.sheet, path, &why)) return failed(QStringLiteral("structure: %1 could not be written (%2)").arg(path, why));
            out["written"] = path;
            if (ai) say(QStringLiteral("[AI] structure diagram %1").arg(path));  // i18n: as is
        }
        if (req.value(QStringLiteral("image")).toBool()) {
            const QImage img = diagramImage(*a.sheet, 2);
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            out["png"] = QString::fromLatin1(png.toBase64());
        }
    }
    if (changes && ai) say(QStringLiteral("[AI] structure %1").arg(QString::fromStdString(rq.op)));  // i18n: as is
    return out;
}

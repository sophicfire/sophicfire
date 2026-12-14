// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57 (docs/commands/batch57_plan.md): the window's part of drawings and sheets. Card 57D: sheets painted as
// pictures (PNG) and pictures read for sheets, given to the core as hooks (core/DrawingSheets.h); card 57E: MCP's
// drawings tool (cmd "drawings", src/McpDrawings.h), whose work is the core's (dn::drawings::request), in one undo step.
#include "MainWindow.h"

#include <QBuffer>
#include <QFont>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/DrawingSheets.h"
#include "core/nodes/Json.h"

namespace {

// A sheet painted on a picture `dpmm` dots per millimetre: white paper, the lines with their dashes, fills with their
// holes (even-odd), words (bold where asked), pictures.
QImage paintedSheet(const dn::PrintSheet& s, double dpmm)
{
    const int w = std::max(1, int(std::lround(s.width * dpmm))), h = std::max(1, int(std::lround(s.height * dpmm)));
    QImage img(w, h, QImage::Format_RGB888);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double H = s.height;
    auto at = [&](const ON_2dPoint& q) { return QPointF(q.x * dpmm, (H - q.y) * dpmm); };
    for (const dn::PrintImage& im : s.images) {
        const QImage pic(im.rgb.data(), im.width, im.height, im.width * 3, QImage::Format_RGB888);
        const QRectF r(at(ON_2dPoint(im.rect.m_min.x, im.rect.m_max.y)), at(ON_2dPoint(im.rect.m_max.x, im.rect.m_min.y)));
        p.drawImage(r, pic);
    }
    for (const dn::PrintPath& path : s.paths) {
        if (path.points.empty()) continue;
        const QColor c(path.color.Red(), path.color.Green(), path.color.Blue());
        QPainterPath pp;
        pp.setFillRule(Qt::OddEvenFill);
        auto ring = [&](const std::vector<ON_2dPoint>& pts, bool close) {
            if (pts.empty()) return;
            pp.moveTo(at(pts[0]));
            for (size_t i = 1; i < pts.size(); ++i) pp.lineTo(at(pts[i]));
            if (close) pp.closeSubpath();
        };
        ring(path.points, path.closed || path.filled);
        if (path.filled) {
            for (const auto& hole : path.holes) ring(hole, true);
            p.fillPath(pp, c);
            continue;
        }
        QPen pen(c, std::max(0.6, path.width * dpmm), Qt::SolidLine, path.dash.empty() ? Qt::RoundCap : Qt::FlatCap, Qt::RoundJoin);
        if (!path.dash.empty()) {
            QVector<qreal> pattern;
            const double pw = std::max(0.6, path.width * dpmm);
            for (double d : path.dash) pattern << std::max(0.1, d * dpmm / pw);
            if (pattern.size() % 2) pattern << pattern.back();
            pen.setDashPattern(pattern);
        }
        p.strokePath(pp, pen);
    }
    for (const dn::PrintText& t : s.texts) {
        QFont f(QStringLiteral("Helvetica"));
        f.setPixelSize(std::max(1, int(std::lround(t.height * dpmm / 0.72))));
        f.setBold(t.bold);
        p.save();
        p.setFont(f);
        p.setPen(QColor(t.color.Red(), t.color.Green(), t.color.Blue()));
        p.translate(at(t.at));
        p.rotate(-t.angle * 180 / ON_PI);
        p.drawText(QPointF(0, 0), QString::fromStdString(t.text));
        p.restore();
    }
    return img;
}

}  // namespace

void MainWindow::installDrawingHooks()
{
    dn::drawings::setPictureHooks(
        [](const std::string& path, int& width, int& height, std::vector<std::uint8_t>& rgb) {
            QImage img(QString::fromStdString(path));
            if (img.isNull()) return false;
            img = img.convertToFormat(QImage::Format_RGB888);
            width = img.width(), height = img.height();
            rgb.resize(size_t(width) * size_t(height) * 3);
            for (int y = 0; y < height; ++y) std::memcpy(rgb.data() + size_t(y) * size_t(width) * 3, img.constScanLine(y), size_t(width) * 3);
            return true;
        },
        [](const dn::PrintSheet& sheet, const std::string& path, int dpi, std::string* why) {
            const QImage img = paintedSheet(sheet, std::clamp(dpi, 20, 600) / 25.4);
            if (img.save(QString::fromStdString(path), "PNG")) return true;
            if (why) *why = path + ": cannot be written";
            return false;
        });
}

QJsonObject MainWindow::mcpDrawingsRequest(const QJsonObject& req)
{
    const bool ai = req.value(QStringLiteral("via")).toString() == u"mcp";
    const auto parsed = dn::json::parse(QJsonDocument(req).toJson(QJsonDocument::Compact).toStdString());
    if (!parsed) return QJsonObject{{"ok", false}, {"error", QStringLiteral("drawings: the request could not be read")}};  // i18n: as is
    dn::drawings::RequestHooks hooks;
    hooks.ai = ai;
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const bool changes = op != u"list" && op != u"export" && !(op == u"draw" && !req.value(QStringLiteral("place")).toBool() &&
                                                                  !req.value(QStringLiteral("layout")).toBool());
    if (changes && m_runner.active()) m_runner.input(dn::Input::escape());
    if (changes) m_doc.beginUndo((ai ? "[AI] drawings " : "drawings ") + op.toStdString());
    const dn::drawings::Reply r = dn::drawings::request(m_doc, *parsed, hooks);
    if (changes) {
        if (r.ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    }
    if (!r.ok) return QJsonObject{{"ok", false}, {"error", QString::fromStdString(r.error)}};
    QJsonObject out{{"ok", true}, {"text", QString::fromStdString(r.text)}};
    if (ai) say(QStringLiteral("[AI] drawings ") + op + (r.written.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(r.written.front())));  // i18n: as is
    if (r.picture) {
        // About 1600 pixels across, whatever the paper.
        const double dpmm = std::clamp(1600.0 / std::max(1.0, r.picture->width), 0.5, 8.0);
        const QImage img = paintedSheet(*r.picture, dpmm);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    return out;
}

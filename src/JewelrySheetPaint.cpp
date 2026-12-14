// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A: painting a jewelry entry's tiles (JewelrySheetPaint.h).
#include "JewelrySheetPaint.h"

#include <QFont>
#include <QPainter>
#include <algorithm>
#include <map>

#include "DiagramPaint.h"
#include "core/Diagram.h"

namespace pv = dn::jewelry::previews;

dn::DiagramSheet jewelryTileSheet(const pv::Tile& t)
{
    if (!t.ok || t.request.steps.empty()) return {};
    dn::DiagramSheet sheet = dn::buildDiagram(t.request);
    // No tile number, title or caption on a picture (whoever shows it writes the names; a blind test must not read them).
    for (dn::DiagramTile& tile : sheet.tiles)
        tile.items.erase(std::remove_if(tile.items.begin(), tile.items.end(), [](const dn::DiagramItem& it) { return it.kind == dn::DiagramItem::Kind::Text; }),
                         tile.items.end());
    return sheet;
}

QImage jewelryTileImage(const dn::DiagramSheet& sheet, int pixels, const std::string& why)
{
    QImage img(pixels, pixels, QImage::Format_RGB32);
    img.fill(QColor(233, 233, 229));  // the tiles' pale grey ground
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (sheet.tiles.empty() || sheet.width <= 0 || sheet.height <= 0) {
        p.setPen(QColor(120, 120, 120));
        QFont f;
        f.setPixelSize(std::max(10, pixels / 26));
        p.setFont(f);
        p.drawText(img.rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, QString::fromStdString(why.empty() ? "not made" : why));
        return img;
    }
    const double s = std::min(pixels / sheet.width, pixels / sheet.height);
    const QImage d = diagramImage(sheet, s * 2);
    p.drawImage(QRectF((pixels - sheet.width * s) / 2, (pixels - sheet.height * s) / 2, sheet.width * s, sheet.height * s), d);
    return img;
}

QImage jewelryTileImage(const pv::Tile& t, int pixels) { return jewelryTileImage(jewelryTileSheet(t), pixels, t.why); }

QImage jewelrySheetImage(const std::vector<pv::Tile>& tiles, int pixels, bool labels)
{
    const int n = int(tiles.size());
    if (n == 0) return {};
    const int cols = n == 4 ? 2 : std::min(n, 4), rows = (n + cols - 1) / cols;
    const int label = labels ? std::max(14, pixels / 16) : 0;
    QImage img(cols * pixels, rows * (pixels + label), QImage::Format_RGB32);
    img.fill(QColor(233, 233, 229));  // the tiles' pale grey ground
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f;
    f.setPixelSize(std::max(10, label - 4));
    p.setFont(f);
    for (int i = 0; i < n; ++i) {
        const int x = (i % cols) * pixels, y = (i / cols) * (pixels + label);
        p.drawImage(QPoint(x, y), jewelryTileImage(tiles[size_t(i)], pixels));
        if (labels) {
            p.setPen(QColor(110, 110, 110));
            p.drawText(QRect(x, y + pixels, pixels, label), Qt::AlignCenter, QString::fromStdString(tiles[size_t(i)].piece));
        }
    }
    // Thin separators between the tiles.
    p.setPen(QPen(QColor(228, 228, 224), 1));
    for (int c = 1; c < cols; ++c) p.drawLine(c * pixels, 0, c * pixels, img.height());
    for (int r = 1; r < rows; ++r) p.drawLine(0, r * (pixels + label), img.width(), r * (pixels + label));
    return img;
}

QImage jewelryPaletteImage(const QImage& in)
{
    const QImage full = in.convertToFormat(QImage::Format_RGB32);
    QVector<QRgb> table;
    for (int g = 0; g < 256; g += 4) table.push_back(qRgb(g, g, g));
    table.push_back(qRgb(255, 255, 255));
    std::map<QRgb, long> counts;
    for (int y = 0; y < full.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(full.constScanLine(y));
        for (int x = 0; x < full.width(); ++x) {
            const QRgb c = row[x];
            if (qRed(c) == qGreen(c) && qGreen(c) == qBlue(c)) continue;
            ++counts[qRgb(qRed(c) & 0xF8, qGreen(c) & 0xF8, qBlue(c) & 0xF8)];
        }
    }
    std::vector<std::pair<long, QRgb>> byUse;
    for (const auto& [c, n] : counts) byUse.push_back({n, c});
    std::sort(byUse.begin(), byUse.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < byUse.size() && table.size() < 256; ++i) table.push_back(byUse[i].second);
    return full.convertToFormat(QImage::Format_Indexed8, table, Qt::ThresholdDither | Qt::AvoidDither);
}

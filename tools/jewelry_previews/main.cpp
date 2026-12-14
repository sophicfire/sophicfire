// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the jewelry types' and styles' pictures without a window.
// Each entry built on its test pieces (core/JewelryPreviews.h) and drawn tile by tile (src/JewelrySheetPaint.h).
//   dnurbs_jewelry_previews OUTDIR [id ...]        the ready-made pictures: <id>.png (8-bit, a palette; a style's four
//                                                 pieces 2 x 2, a type's piece from two sides) and <id>.json (style_fit
//                                                 on each piece, grams, carats, the hash of the entry's JSON); no ids:
//                                                 every library entry
//   dnurbs_jewelry_previews --hashes               every entry's id and hash, one a line
//   dnurbs_jewelry_previews --contact OUT.png DIR [id ...]  the pictures in DIR on one sheet, four a row, each with its id
//   dnurbs_jewelry_previews --sheet OUT.png id     one entry's comparison sheet: its name over it, each piece named
//   dnurbs_jewelry_previews --tiles OUTDIR [id ...]  for the blind test (tools/eval/jewelry_sheet_eval.py): each tile alone,
//                                                 in greys and with no name, <id>__<piece>[__side].png, and beside it
//                                                 <id>__<piece>[__side].json (style_fit and every jewelry measure)
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "DiagramPaint.h"
#include "JewelrySheetPaint.h"
#include "core/File3dm.h"
#include "core/JewelryFit.h"
#include "core/JewelryPreviews.h"
#include "core/nodes/Json.h"

namespace pv = dn::jewelry::previews;
using Json = dn::json::Value;

namespace {

bool writeText(const QString& path, const std::string& text)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(QByteArray::fromStdString(text));
    return true;
}

std::vector<std::string> idsFrom(int argc, char** argv, int first)
{
    std::vector<std::string> ids;
    for (int i = first; i < argc; ++i) ids.push_back(argv[i]);
    if (ids.empty()) ids = pv::previewIds();
    return ids;
}

}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [id ...] | --hashes | --contact OUT.png DIR [id ...] | --sheet OUT.png id | --tiles OUTDIR [id ...]\n", argv[0]);
        return 2;
    }
    if (!std::strcmp(argv[1], "--hashes")) {
        for (const std::string& id : pv::previewIds()) std::printf("%s %s\n", id.c_str(), pv::entryHash(id).c_str());
        return 0;
    }
    if (!std::strcmp(argv[1], "--contact") && argc >= 4) {
        QDir dir(QString::fromLocal8Bit(argv[3]));
        QStringList files;
        for (int i = 4; i < argc; ++i) files << QString::fromLocal8Bit(argv[i]) + QStringLiteral(".png");
        if (files.isEmpty()) files = dir.entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
        if (files.isEmpty()) return 1;
        const int cols = std::min<int>(4, int(files.size())), w = 300, pad = 8, label = 20;
        const int rows = int((files.size() + cols - 1) / cols);
        QImage sheet(cols * (w + pad) + pad, rows * (w + label + pad) + pad, QImage::Format_RGB32);
        sheet.fill(QColor(228, 228, 224));
        QPainter p(&sheet);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f;
        f.setPixelSize(13);
        p.setFont(f);
        for (int i = 0; i < files.size(); ++i) {
            const QImage img(dir.filePath(files[i]));
            const QRect cell(pad + (i % cols) * (w + pad), pad + (i / cols) * (w + label + pad), w, w);
            const QSize s = img.size().scaled(cell.size(), Qt::KeepAspectRatio);
            p.fillRect(cell, Qt::white);
            p.drawImage(QRect(cell.left() + (w - s.width()) / 2, cell.top() + (w - s.height()) / 2, s.width(), s.height()), img);
            p.setPen(QColor(40, 40, 40));
            p.drawText(QRect(cell.left(), cell.bottom(), w, label), Qt::AlignCenter, QFileInfo(files[i]).completeBaseName());
        }
        p.end();
        return sheet.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    loadDiagramFonts();
    if (!std::strcmp(argv[1], "--sheet") && argc >= 4) {
        const std::vector<pv::Tile> tiles = pv::makeSheet(argv[3]);
        if (tiles.empty()) return 1;
        const QImage body = jewelrySheetImage(tiles, 420, true);
        const int head = 44;
        QImage img(body.width(), body.height() + head, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f(QStringLiteral("IBM Plex Mono"));
        f.setPixelSize(18);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(23, 25, 28));
        const pv::Tile& t0 = tiles.front();
        p.drawText(QRect(14, 0, img.width() - 28, head), Qt::AlignVCenter | Qt::AlignLeft,
                   QString::fromStdString(t0.name) + QStringLiteral("  ") + QString::fromStdString(t0.nameZh));
        p.drawImage(0, head, body);
        p.end();
        for (const pv::Tile& t : tiles) {
            std::printf("%s on %s: %d of %d criteria", t.id.c_str(), t.piece.c_str(), t.fit.passed, t.fit.total());
            std::printf(", %.2f g, %.3f ct, %.2f s%s%s\n", t.weight.grams, t.weight.carats, t.seconds, t.ok ? "" : ": ", t.why.c_str());
            for (const auto& r : t.fit.rows)
                std::printf("   %s %s = %.3f%s%s\n", r.pass ? "pass" : "MISS", r.measure.c_str(), r.value, r.miss.empty() ? "" : "  ", r.miss.c_str());
            for (const auto& n : t.notes) std::printf("   note: %s\n", n.c_str());
            std::map<std::string, int> roles;
            for (const auto& part : t.built.parts) ++roles[part.role];
            std::printf("   parts:");
            for (const auto& [r, n] : roles) std::printf(" %s %d", r.c_str(), n);
            std::printf("\n");
        }
        return img.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    if (!std::strcmp(argv[1], "--tiles") && argc >= 3) {
        const QString out = QString::fromLocal8Bit(argv[2]);
        QDir().mkpath(out);
        int bad = 0;
        for (const std::string& id : idsFrom(argc, argv, 3)) {
            const std::vector<pv::Tile> tiles = pv::makeSheet(id);
            for (size_t i = 0; i < tiles.size(); ++i) {
                const pv::Tile& t = tiles[i];
                bool second = false;
                for (size_t j = 0; j < i; ++j) second = second || tiles[j].piece == t.piece;
                const QString stem = QString::fromStdString(id + "__" + t.piece + (second ? "__side" : ""));
                if (!t.ok) {
                    std::printf("%s: not made: %s\n", stem.toUtf8().constData(), t.why.c_str());
                    ++bad;
                    continue;
                }
                const QImage img = jewelryTileImage(t, 480).convertToFormat(QImage::Format_Grayscale8);
                img.save(out + u'/' + stem + QStringLiteral(".png"));
                Json j = Json::object();
                j.set("id", Json::string(id));
                j.set("piece", Json::string(t.piece));
                j.set("side", Json::boolean(second));
                Json fit = Json::object();
                fit.set("passed", Json::number(t.fit.passed));
                fit.set("of", Json::number(t.fit.total()));
                Json rows = Json::array();
                for (const auto& r : t.fit.rows) {
                    Json x = Json::object();
                    x.set("measure", Json::string(r.measure));
                    x.set("pass", Json::boolean(r.pass));
                    x.set("value", Json::number(r.value));
                    if (!r.miss.empty()) x.set("miss", Json::string(r.miss));
                    rows.push(x);
                }
                fit.set("rows", rows);
                j.set("fit", fit);
                Json ms = Json::object();
                for (const auto& [name, v] : dn::jewelry::fit::measureAll(t.built)) ms.set(name, Json::number(v));
                j.set("measures", ms);
                j.set("grams", Json::number(t.weight.grams));
                j.set("carats", Json::number(t.weight.carats));
                j.set("seconds", Json::number(t.seconds));
                writeText(out + u'/' + stem + QStringLiteral(".json"), dn::json::write(j, 1) + "\n");
                std::printf("%s: %d/%d\n", stem.toUtf8().constData(), t.fit.passed, t.fit.total());
                std::fflush(stdout);
            }
        }
        return bad ? 1 : 0;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(out);
    int bad = 0;
    for (const std::string& id : idsFrom(argc, argv, 2)) {
        std::string why;
        const std::string hash = pv::entryHash(id, &why);
        if (hash.empty()) {
            std::printf("%s: not an entry: %s\n", id.c_str(), why.c_str());
            ++bad;
            continue;
        }
        const std::vector<pv::Tile> tiles = pv::makeSheet(id);
        const QImage img = jewelryPaletteImage(jewelrySheetImage(tiles, pv::kTilePixels));
        if (img.isNull() || !img.save(out + u'/' + QString::fromStdString(id) + QStringLiteral(".png"), "PNG", 9)) {
            std::printf("%s: the picture was not written\n", id.c_str());
            ++bad;
            continue;
        }
        const pv::Meta meta = pv::metaOf(id, tiles, hash);
        if (!writeText(out + u'/' + QString::fromStdString(id) + QStringLiteral(".json"), pv::metaJson(meta))) ++bad;
        std::printf("%s: fit %d/%d, %.1f s\n", id.c_str(), meta.passed, meta.total, meta.seconds);
        std::fflush(stdout);
    }
    return bad ? 1 : 0;
}

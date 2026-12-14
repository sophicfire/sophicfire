// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B (docs/commands/batch66_jewelry_language.md "66B"): the jewelry piece types' pictures without a window. Each
// type built by JewelryPiece's builder (core/JewelryPiece.h) and drawn from its three views.
//   dnurbs_jewelry_pieces --contact OUT.png [type ...]   every type (or those named) a row: its name, size, metal, weight
//                                                       and criteria, then its three views, each with a millimetre bar
//   dnurbs_jewelry_pieces --tiles OUTDIR [type ...]      for the blind test (tools/eval/jewelry_sheet_eval.py --types):
//                                                       each view alone, in greys, no names, <id>__<view>.png, and beside
//                                                       it <id>__<view>.json (the type's criteria, every measure, grams)
//   dnurbs_jewelry_pieces --sheet OUT.png type [Key=Value ...]  one piece with any parameters, its views named; prints
//                                                       its criteria, parts and description
//   dnurbs_jewelry_pieces --set OUT.png type key v1,v2,... [Key=Value ...]  a size set side by side (one view)
//   dnurbs_jewelry_pieces --views OUT.png type [Key=Value ...]  card 66G: the three views in greys, nothing written
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "DiagramPaint.h"
#include "JewelrySheetPaint.h"
#include "core/File3dm.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/nodes/Json.h"

namespace jp = dn::jewelry::piece;
using Json = dn::json::Value;

namespace {

bool writeText(const QString& path, const std::string& text)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(QByteArray::fromStdString(text));
    return true;
}

dn::DiagramSheet sheetOf(const jp::Built& b, int view)
{
    dn::DiagramSheet s = dn::buildDiagram(jp::viewRequest(b, view));
    for (dn::DiagramTile& t : s.tiles)
        t.items.erase(std::remove_if(t.items.begin(), t.items.end(), [](const dn::DiagramItem& it) { return it.kind == dn::DiagramItem::Kind::Text; }),
                      t.items.end());
    return s;
}

// A view as a picture; with `bar` a millimetre bar in its lower left corner.
QImage viewImage(const jp::Built& b, int view, int pixels, bool bar)
{
    const dn::DiagramSheet s = sheetOf(b, view);
    QImage img = jewelryTileImage(s, pixels);
    if (!bar || s.width <= 0 || s.height <= 0) return img;
    const double px = std::min(pixels / s.width, pixels / s.height) * s.scale;  // pixels per mm
    double mm = 1;
    for (double c : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0})
        if (c * px <= 0.3 * pixels) mm = c;
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const int x0 = 10, y0 = pixels - 12, len = int(std::lround(mm * px));
    p.setPen(QPen(QColor(60, 60, 60), 2));
    p.drawLine(x0, y0, x0 + len, y0);
    p.drawLine(x0, y0 - 4, x0, y0 + 2);
    p.drawLine(x0 + len, y0 - 4, x0 + len, y0 + 2);
    QFont f;
    f.setPixelSize(11);
    p.setFont(f);
    p.drawText(QPoint(x0 + len + 5, y0 + 4), QString::fromStdString(std::to_string(int(mm)) + " mm"));
    return img;
}

jp::Params paramsFrom(const std::string& type, int argc, char** argv, int first)
{
    jp::Params p;
    p.type = type;
    for (int i = first; i < argc; ++i) {
        const std::string a = argv[i];
        const size_t eq = a.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = jp::keyOf(a.substr(0, eq)), v = a.substr(eq + 1);
        if (k == "style") p.style = v;
        else p.values[k] = v;
    }
    return p;
}

std::vector<std::string> idsFrom(int argc, char** argv, int first)
{
    std::vector<std::string> ids;
    for (int i = first; i < argc; ++i)
        if (!std::strchr(argv[i], '=')) ids.push_back(argv[i]);
    if (ids.empty()) ids = jp::typeIds();
    return ids;
}

void printFit(const jp::Built& b)
{
    std::printf("%s: %d of %d criteria, %.2f g, %.3f ct, %zu parts\n", b.params.type.c_str(), b.fit.passed, b.fit.total(), b.weight.grams, b.weight.carats,
                b.piece.parts.size());
    for (const auto& r : b.fit.rows)
        std::printf("   %s %s = %.3f%s%s\n", r.pass ? "pass" : "MISS", r.measure.c_str(), r.value, r.miss.empty() ? "" : "  ", r.miss.c_str());
    for (const auto& n : b.piece.notes) std::printf("   note: %s\n", n.c_str());
    std::map<std::string, int> parts;
    for (const auto& q : b.partOf) ++parts[q];
    std::printf("   parts:");
    for (const auto& [k, n] : parts) std::printf(" %s %d", k.c_str(), n);
    std::printf("\n   %s\n", b.description.c_str());
}

}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s --contact OUT.png [type ...] | --tiles OUTDIR [type ...] | --sheet OUT.png type [Key=Value ...] | --views OUT.png type [Key=Value ...] | --set OUT.png type key v1,v2 [Key=Value ...]\n", argv[0]);
        return 2;
    }
    loadDiagramFonts();
    const std::string mode = argv[1];
    if (mode == "--contact") {
        const std::vector<std::string> ids = idsFrom(argc, argv, 3);
        const int tile = 260, label = 300, pad = 6, row = tile + pad;
        QImage img(label + 3 * (tile + pad) + pad, int(ids.size()) * row + pad, QImage::Format_RGB32);
        img.fill(QColor(250, 250, 248));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        int bad = 0;
        for (size_t i = 0; i < ids.size(); ++i) {
            jp::Params prm;
            prm.type = ids[i];
            jp::Built b;
            std::string why;
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok = jp::build(prm, b, why);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            const int y = pad + int(i) * row;
            QFont f(QStringLiteral("IBM Plex Mono"));
            f.setPixelSize(15);
            f.setBold(true);
            p.setFont(f);
            p.setPen(QColor(23, 25, 28));
            const Json about = jp::typeAbout(ids[i]);
            p.drawText(QRect(pad, y, label - 2 * pad, 22), Qt::AlignLeft | Qt::AlignVCenter,
                       QString::fromStdString(about.str("name", ids[i]) + "  ") + QString::fromStdString(about.str("name_zh")));
            QFont g;
            g.setPixelSize(12);
            p.setFont(g);
            p.setPen(QColor(70, 70, 70));
            std::string lines;
            if (!ok) lines = "not made: " + why, ++bad;
            else {
                char buf[300];
                std::snprintf(buf, sizeof buf, "%s\n%s\n%.2f g, %d stones, %.2f ct\ncriteria %d of %d\n%zu parts, %.1f s\nviews: ", b.sizeText.empty() ? "" : b.sizeText.c_str(),
                              b.weight.metalName.c_str(), b.weight.grams, b.weight.gems, b.weight.carats, b.fit.passed, b.fit.total(), b.piece.parts.size(), secs);
                lines = buf;
                const auto vn = jp::viewNames(b.family);
                for (size_t k = 0; k < vn.size(); ++k) lines += (k ? ", " : "") + vn[k];
                if (!b.centreText.empty()) lines = "centre " + b.centreText + "\n" + lines;
                for (const auto& r : b.fit.rows)
                    if (!r.pass) lines += "\nMISS " + r.measure + ": " + r.miss;
                printFit(b);
            }
            p.drawText(QRect(pad, y + 24, label - 2 * pad, tile - 24), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, QString::fromStdString(lines));
            if (ok)
                for (int v = 0; v < 3; ++v) p.drawImage(QPoint(label + v * (tile + pad), y), viewImage(b, v, tile, true));
            std::fflush(stdout);
        }
        p.end();
        return img.save(QString::fromLocal8Bit(argv[2])) && !bad ? 0 : 1;
    }
    if (mode == "--tiles") {
        const QString out = QString::fromLocal8Bit(argv[2]);
        QDir().mkpath(out);
        int bad = 0;
        for (const std::string& id : idsFrom(argc, argv, 3)) {
            jp::Params prm;
            prm.type = id;
            jp::Built b;
            std::string why;
            if (!jp::build(prm, b, why)) {
                std::printf("%s: not made: %s\n", id.c_str(), why.c_str());
                ++bad;
                continue;
            }
            const auto vn = jp::viewNames(b.family);
            for (int v = 0; v < 3; ++v) {
                const QString stem = QString::fromStdString(id + "__" + vn[size_t(v)]);
                viewImage(b, v, 480, false).convertToFormat(QImage::Format_Grayscale8).save(out + u'/' + stem + QStringLiteral(".png"));
                Json j = Json::object();
                j.set("id", Json::string(id));
                j.set("piece", Json::string(vn[size_t(v)]));
                j.set("side", Json::boolean(v > 0));
                Json fit = Json::object();
                fit.set("passed", Json::number(b.fit.passed));
                fit.set("of", Json::number(b.fit.total()));
                Json rows = Json::array();
                for (const auto& r : b.fit.rows) {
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
                for (const auto& [name, val] : dn::jewelry::fit::measureAll(b.piece)) ms.set(name, Json::number(val));
                for (const auto& [name, val] : jp::pieceMeasures(b.piece)) ms.set(name, Json::number(val));
                j.set("measures", ms);
                j.set("grams", Json::number(b.weight.grams));
                j.set("carats", Json::number(b.weight.carats));
                writeText(out + u'/' + stem + QStringLiteral(".json"), dn::json::write(j, 1) + "\n");
            }
            std::printf("%s: %d/%d\n", id.c_str(), b.fit.passed, b.fit.total());
            std::fflush(stdout);
        }
        return bad ? 1 : 0;
    }
    if (mode == "--sheet" && argc >= 4) {
        const jp::Params prm = paramsFrom(argv[3], argc, argv, 4);
        jp::Built b;
        std::string why;
        if (!jp::build(prm, b, why)) {
            std::printf("not made: %s\n", why.c_str());
            return 1;
        }
        printFit(b);
        const int tile = 420, head = 40;
        QImage img(3 * tile, tile + head, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        QFont f(QStringLiteral("IBM Plex Mono"));
        f.setPixelSize(16);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(23, 25, 28));
        p.drawText(QRect(12, 0, img.width() - 24, head), Qt::AlignVCenter | Qt::AlignLeft,
                   QString::fromStdString(b.typeName + (prm.style.empty() ? "" : " / " + prm.style) + "  " + b.sizeText + "  " + std::to_string(b.weight.grams).substr(0, 5) + " g"));
        for (int v = 0; v < 3; ++v) p.drawImage(QPoint(v * tile, head), viewImage(b, v, tile, true));
        p.end();
        return img.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    // Card 66G: a piece's three views side by side, in greys, with no name, title or bar: the multi-view picture an AI
    // client works back from (get_guide topic=jewelry, "From pictures"); tools/eval/jewelry_from_pictures.py makes a set.
    if (mode == "--views" && argc >= 4) {
        const jp::Params prm = paramsFrom(argv[3], argc, argv, 4);
        jp::Built b;
        std::string why;
        if (!jp::build(prm, b, why)) {
            std::printf("not made: %s\n", why.c_str());
            return 1;
        }
        const int tile = 420;
        QImage img(3 * tile, tile, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        for (int v = 0; v < 3; ++v) p.drawImage(QPoint(v * tile, 0), viewImage(b, v, tile, false));
        p.end();
        std::printf("%s%s: %zu parts, %.2f g\n", b.params.type.c_str(), prm.style.empty() ? "" : (" / " + prm.style).c_str(), b.piece.parts.size(), b.weight.grams);
        return img.convertToFormat(QImage::Format_Grayscale8).save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    if (mode == "--set" && argc >= 6) {
        const jp::Params prm = paramsFrom(argv[3], argc, argv, 6);
        std::vector<std::string> values;
        std::string list = argv[5];
        for (size_t s = 0; s <= list.size();) {
            const size_t c = list.find(',', s);
            values.push_back(list.substr(s, c == std::string::npos ? std::string::npos : c - s));
            if (c == std::string::npos) break;
            s = c + 1;
        }
        std::vector<jp::SetItem> items;
        std::string why;
        if (!jp::buildSet(prm, jp::keyOf(argv[4]), values, items, why)) {
            std::printf("not made: %s\n", why.c_str());
            return 1;
        }
        // All in one piece, side by side, from the first view.
        jp::Built all = items.front().built;
        all.piece.parts.clear();
        for (const jp::SetItem& it : items) {
            std::printf("%s: %.2f g, %.3f ct, %d of %d%s%s\n", it.label.c_str(), it.built.weight.grams, it.built.weight.carats, it.built.fit.passed, it.built.fit.total(),
                        it.check.empty() ? "" : ", check: ", it.check.c_str());
            for (const auto& q : it.built.piece.parts) {
                dn::jewelry::Part c = q;
                std::unique_ptr<ON_Geometry> g(q.geometry->Duplicate());
                g->Translate(it.offset);
                c.geometry = std::shared_ptr<const ON_Geometry>(g.release());
                all.piece.parts.push_back(std::move(c));
            }
        }
        const int w = 900, h = 900;
        QImage img(w, h + 40, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        const dn::DiagramSheet s = sheetOf(all, 0);
        p.drawImage(QPoint(0, 0), jewelryTileImage(s, h));
        QFont f;
        f.setPixelSize(13);
        p.setFont(f);
        p.setPen(QColor(40, 40, 40));
        std::string labels;
        for (const auto& it : items) labels += it.label + "    ";
        p.drawText(QRect(10, h, w - 20, 40), Qt::AlignCenter, QString::fromStdString(labels));
        p.end();
        return img.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    std::fprintf(stderr, "unknown mode %s\n", argv[1]);
    return 2;
}

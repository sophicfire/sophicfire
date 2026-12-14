// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): makes the architectural styles' ready-made preview
// pictures without a window. Each style built on the slab test mass (30 x 18 x 12 m) with simple detail and drawn as one
// tile of the comparison sheet, no names on it (core/arch/ArchPreviews.h); <id>.png (8-bit, a palette) and <id>.json
// (style_fit, seconds, the hash of the style's JSON) written into OUTDIR. tools/arch_styles/make_previews.py runs several
// of these side by side.
//   dnurbs_arch_previews OUTDIR [id ...]        the ids given (none: every library style but neutral)
//   dnurbs_arch_previews --hashes               every style's id and hash, one a line
//   DNURBS_PREVIEW_MASS=tower dnurbs_arch_previews OUTDIR id ...   card 65B: on another test mass (for looking, not the previews)
//   dnurbs_arch_previews --contact OUT.png DIR [id ...]  the pictures in DIR on one sheet, eight a row (the ids given, in
//                                               their order, else all in id order), each with its id under it
//   dnurbs_arch_previews --sampler OUT.png [W] [H]  card 65D: one tile a material (each drawing and its variants) on a
//                                               small block W x H metres (default 8 x 6; larger: smaller on the tile)
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <map>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "DiagramPaint.h"
#include "core/Diagram.h"
#include "core/File3dm.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/StyleSheet.h"

namespace pv = dn::arch::previews;

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [id ...] | --hashes | --contact OUT.png DIR [id ...]\n", argv[0]);
        return 2;
    }
    if (!std::strcmp(argv[1], "--hashes")) {
        for (const std::string& id : pv::previewIds()) std::printf("%s %s\n", id.c_str(), pv::styleHash(id).c_str());
        return 0;
    }
    if (!std::strcmp(argv[1], "--contact") && argc >= 4) {
        QDir dir(QString::fromLocal8Bit(argv[3]));
        QStringList files;
        for (int i = 4; i < argc; ++i) files << QString::fromLocal8Bit(argv[i]) + QStringLiteral(".png");
        if (files.isEmpty()) files = dir.entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
        if (files.isEmpty()) return 1;
        const QImage first(dir.filePath(files.front()));
        const int cols = std::min<int>(8, int(files.size())), w = first.isNull() ? 465 : first.width() / 2, h = first.isNull() ? 450 : first.height() / 2, pad = 6, label = 18;
        const int rows = int((files.size() + cols - 1) / cols);
        QImage sheet(cols * (w + pad) + pad, rows * (h + label + pad) + pad, QImage::Format_RGB32);
        sheet.fill(QColor(228, 228, 224));
        QPainter p(&sheet);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f;
        f.setPixelSize(12);
        p.setFont(f);
        for (int i = 0; i < files.size(); ++i) {
            const QImage img(dir.filePath(files[i]));
            const QRect r(pad + (i % cols) * (w + pad), pad + (i / cols) * (h + label + pad), w, h);
            p.drawImage(r, img);
            p.setPen(QColor(40, 40, 40));
            p.drawText(QRect(r.left(), r.bottom(), w, label), Qt::AlignCenter, QFileInfo(files[i]).completeBaseName());
        }
        p.end();
        return sheet.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    loadDiagramFonts();
    if (!std::strcmp(argv[1], "--sampler") && argc >= 3) {
        // Card 65D: each material on a block (walls; a roof material on a sloped slab over a plain block), metres.
        const double W = argc >= 4 ? std::atof(argv[3]) : 8, H = argc >= 5 ? std::atof(argv[4]) : 6, D = 0.75 * W;
        auto block = [](ON_3dPoint a, ON_3dPoint b, double zFront, double zBack) {
            const ON_3dPoint c[8] = {ON_3dPoint(a.x, a.y, a.z), ON_3dPoint(b.x, a.y, a.z), ON_3dPoint(b.x, b.y, a.z), ON_3dPoint(a.x, b.y, a.z),
                                     ON_3dPoint(a.x, a.y, zFront), ON_3dPoint(b.x, a.y, zFront), ON_3dPoint(b.x, b.y, zBack), ON_3dPoint(a.x, b.y, zBack)};
            return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
        };
        struct Sample {
            const char* name;
            bool roof;
        };
        const Sample samples[] = {{"red brick (stretcher bond)", false}, {"Flemish bond brick", false},    {"recycled brick and tile wapan wall", false},
                                  {"grey stone (coursed)", false},        {"thin layered grey stone", false}, {"cedar slats", false},
                                  {"larch boards", false},                {"fair-faced concrete", false},    {"bamboo-board concrete", false},
                                  {"grey clay tile (roof)", true},        {"copper sheet (roof)", true},     {"clear glass", false}};
        dn::DiagramRequest rq;
        rq.style = &dn::arch::style::sheetDiagramStyle();
        rq.columns = 4;
        for (const Sample& sm : samples) {
            dn::DiagramStep step;
            step.title = sm.name;
            step.legend = false;
            dn::DiagramObject o;
            if (sm.roof) {
                o.geometry = block(ON_3dPoint(0, 0, 0), ON_3dPoint(W, D, 0), 0.55 * H, 0.55 * H);
                step.objects.push_back(o);
                o.geometry = block(ON_3dPoint(-0.4, -0.6, 0.55 * H), ON_3dPoint(W + 0.4, D + 0.6, 0.55 * H + 0.0), 0.55 * H + 0.25, H + 0.25);
                o.material = sm.name;
                step.objects.push_back(o);
            } else {
                o.geometry = block(ON_3dPoint(0, 0, 0), ON_3dPoint(W, sm.name[0] == 'c' && sm.name[1] == 'l' ? 0.2 : D, 0), H, H);
                o.material = sm.name;
                step.objects.push_back(o);
            }
            rq.steps.push_back(std::move(step));
        }
        const dn::DiagramSheet sheet = dn::buildDiagram(rq);
        return diagramImage(sheet, 1.5).save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    if (!std::strcmp(argv[1], "--sheet") && argc >= 5) {
        // Card 65F: before/after sheets. Each TITLE=STYLE (a style's id, or a style written as JSON) built on MASS (a test
        // mass, or "group": a main block and two lower wings with gaps between) and drawn side by side, its title over it;
        // TYPOLOGY keep or regroup; DETAIL simple or full.
        const std::string mass = argv[3];
        std::string typology = "keep", detail = "full";
        dn::DiagramRequest rq;
        rq.style = &dn::arch::style::sheetDiagramStyle();
        int n = 0;
        for (int i = 4; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "keep" || a == "regroup") {
                typology = a;
                continue;
            }
            if (a == "simple" || a == "full") {
                detail = a;
                continue;
            }
            const size_t eq = a.find('=');
            const std::string title = eq == std::string::npos ? a : a.substr(0, eq), token = eq == std::string::npos ? a : a.substr(eq + 1);
            pv::Tile t;
            if (mass == "group") {
                auto box = [](double x0, double y0, double x1, double y1, double h) {
                    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0),
                                             ON_3dPoint(x0, y0, h), ON_3dPoint(x1, y0, h), ON_3dPoint(x1, y1, h), ON_3dPoint(x0, y1, h)};
                    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
                };
                const double k = 1000;  // millimetres, as the test masses
                t = pv::makeTileOn(token, {box(0, 20 * k, 36 * k, 34 * k, 13 * k), box(0, 0, 11 * k, 15 * k, 13 * k), box(25 * k, 0, 36 * k, 15 * k, 13 * k)}, k, detail,
                                   false, nullptr, typology);
            } else {
                t = pv::makeTile(token, mass, detail, false, nullptr, typology);
            }
            if (!t.ok || t.request.steps.empty()) {
                std::printf("%s: not made: %s\n", title.c_str(), t.why.c_str());
                continue;
            }
            dn::DiagramStep step = t.request.steps.front();
            step.title = title;
            step.caption.clear();
            rq.steps.push_back(std::move(step));
            rq.metersPerUnit = t.request.metersPerUnit;
            ++n;
            std::printf("%s: %d of %d traits, %.1f s\n", title.c_str(), t.fit.passed, t.fit.total(), t.seconds);
            for (const std::string& note : t.notes) std::printf("  %s\n", note.c_str());
            for (const auto& row : t.fit.rows)
                if (!row.pass) std::printf("  missed %s = %.2f\n", row.measure.c_str(), row.value);
        }
        if (n == 0) return 1;
        rq.columns = std::min(n, 4);
        const dn::DiagramSheet sheet = dn::buildDiagram(rq);
        return diagramImage(sheet, 1.4).save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(out);
    std::vector<std::string> ids;
    for (int i = 2; i < argc; ++i) ids.push_back(argv[i]);
    if (ids.empty()) ids = pv::previewIds();
    int bad = 0;
    for (const std::string& id : ids) {
        std::string why;
        const std::string hash = pv::styleHash(id, &why);
        if (hash.empty()) {
            std::printf("%s: not a style: %s\n", id.c_str(), why.c_str());
            ++bad;
            continue;
        }
        // Card 65B: DNURBS_PREVIEW_MASS=house|tower|plot|curved draws on another test mass (to look at; previews stay on the slab).
        const char* massEnv = std::getenv("DNURBS_PREVIEW_MASS");
        const pv::Tile t = pv::makeTile(id, massEnv && *massEnv ? massEnv : "slab");
        pv::Meta meta = pv::metaOf(t, hash);
        meta.id = id;
        if (!t.ok) {
            std::printf("%s: not made: %s\n", id.c_str(), t.why.c_str());
            ++bad;
            continue;
        }
        const dn::DiagramSheet sheet = dn::buildDiagram(t.request);
        // A palette of 256 colours: line drawings in a few tints keep their look at a fraction of the size. Card 65D: the
        // palette made here (64 greys, so the light material hatching keeps its tone, and the picture's most used other
        // colours), not Qt's colour cube, which turned the pale hatch lines white.
        const QImage full = diagramImage(sheet, pv::kPreviewScale).convertToFormat(QImage::Format_RGB32);
        QVector<QRgb> table;
        for (int g = 0; g < 256; g += 4) table.push_back(qRgb(g, g, g));
        table.push_back(qRgb(255, 255, 255));
        {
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
        }
        const QImage img = full.convertToFormat(QImage::Format_Indexed8, table, Qt::ThresholdDither | Qt::AvoidDither);
        // Card 74A: a style written as JSON (a design move's, dn::arch::design_moves::asStyle) is named after its id.
        const std::string name = !id.empty() && id[0] == '{' && !t.id.empty() ? t.id : id;
        const QString png = out + u'/' + QString::fromStdString(name) + QStringLiteral(".png");
        if (img.isNull() || !img.save(png, "PNG", 9)) {
            std::printf("%s: the picture was not written\n", id.c_str());
            ++bad;
            continue;
        }
        QFile f(out + u'/' + QString::fromStdString(name) + QStringLiteral(".json"));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            ++bad;
            continue;
        }
        f.write(QByteArray::fromStdString(pv::metaJson(meta)));
        std::printf("%s: fit %d/%d, %.1f s\n", id.c_str(), meta.passed, meta.total, meta.seconds);
        std::fflush(stdout);
    }
    return bad ? 1 : 0;
}

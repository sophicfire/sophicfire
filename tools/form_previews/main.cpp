// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61E (docs/commands/batch61_form_styles.md "61E"): makes the form languages' ready-made preview pictures without a
// window. Each language run on the long test box (as the app runs it: OCCT's fillets when it is built in) and drawn as
// one tile of the comparison sheet (core/FormPreviews.h); <id>.png and <id>.json (style_fit, steps, gaps, the hash of the
// language's JSON) written into OUTDIR. tools/form_styles/make_previews.py runs several of these side by side.
//   dnurbs_form_previews OUTDIR [id ...]        the ids given (none: every library language but neutral)
//   dnurbs_form_previews --hashes               every language's id and hash, one a line
//   dnurbs_form_previews --contact OUT.png DIR  the pictures in DIR on one sheet, six a row (fewer: one row), in id order
// Card 61F (the languages' distinctness check, tools/form_styles/distinctness.py):
//   dnurbs_form_previews --measure OUTDIR SHAPE id|file.json ...   each language (a library id, or a draft's JSON file) on
//                                                        the test shape SHAPE (box, cylinder, blob, tube):
//                                                        <id>_<shape>.png and .json (style_fit and every measure)
//   dnurbs_form_previews --thumbs DIR                    each picture's drawing (the caption cut off) in grey, 48 x 48, one a
//                                                        line: "name v v v ..." (0 white, 255 black ink)
//   dnurbs_form_previews --grey IN.png OUT.png            the drawing only (no caption), in grey: for blind recognition
// Card FORMUSE (the languages on several bases and on real ones):
//   dnurbs_form_previews --set OUTDIR SHAPE id ...        each library language on SHAPE (tube, blob, shell ...) as the
//                                                        window's preview set: <id>@<shape>.png (310 x 300, a palette of
//                                                        colours: small) and <id>@<shape>.json (as <id>.json)
//   --measure's SHAPE may be a test base (shell, vessel: SectionCage SubD bases, run with their named loops) or
//   BASE@nurbs (the base made NURBS first and run as a plain polysurface); DNURBS_FORMUSE_BASE=0 runs a base the way
//   the executor did before card FORMUSE (the SubD given as it is, no loops): the before / after counts.
//   Card FORMFIX: DNURBS_FORMFIX_MERGE=0 makes a base NURBS a patch a quad, as before the card (bases are merged now).
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "DiagramPaint.h"
#include "core/Diagram.h"
#include "core/File3dm.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"

#ifdef DNURBS_HAS_OCCT
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#endif

namespace pv = dn::form::previews;

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
#ifdef DNURBS_HAS_OCCT
    // As the app does at start (src/main.cpp): the same kernels make the same shapes.
    dn::occt::installEdgeRounding();
    dn::occt::installFaceOffsetting();
    dn::occt::installDirectEdit();
    dn::occt::installFaceOps();
    dn::occt::installFeatureRemoval();
#endif
    // Card 61F: on a machine busy with other work (every core taken), a step's 25 s of wall time is a few seconds of work
    // and slow steps drop out of the pictures; DNURBS_PREVIEW_TIME_FACTOR (1 to 6) stretches the limits so the pictures
    // show what a quiet machine makes in the normal ones. Not for the window or FormStyle: only these pictures.
    double slow = 1;
    if (const char* f = std::getenv("DNURBS_PREVIEW_TIME_FACTOR")) slow = std::clamp(std::atof(f), 1.0, 6.0);
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [id ...] | --hashes | --contact OUT.png DIR\n", argv[0]);
        return 2;
    }
    if (!std::strcmp(argv[1], "--hashes")) {
        for (const std::string& id : pv::previewIds()) std::printf("%s %s\n", id.c_str(), pv::languageHash(id).c_str());
        return 0;
    }
    if (!std::strcmp(argv[1], "--contact") && argc >= 4) {
        QDir dir(QString::fromLocal8Bit(argv[3]));
        const QStringList files = dir.entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
        if (files.isEmpty()) return 1;
        const int cols = std::min<int>(6, int(files.size())), w = 310, h = 300, pad = 6;
        const int rows = int((files.size() + cols - 1) / cols);
        QImage sheet(cols * (w + pad) + pad, rows * (h + pad) + pad, QImage::Format_RGB32);
        sheet.fill(QColor(228, 228, 224));
        QPainter p(&sheet);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        for (int i = 0; i < files.size(); ++i) {
            const QImage img(dir.filePath(files[i]));
            p.drawImage(QRect(pad + (i % cols) * (w + pad), pad + (i / cols) * (h + pad), w, h), img);
        }
        p.end();
        return sheet.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    // The drawing of a tile without its caption (name, fit) at the bottom: the top 81 % of the picture.
    auto drawingOf = [](const QImage& img) { return img.copy(0, 0, img.width(), int(img.height() * 0.81)).convertToFormat(QImage::Format_Grayscale8); };
    if (!std::strcmp(argv[1], "--thumbs") && argc >= 3) {
        QDir dir(QString::fromLocal8Bit(argv[2]));
        for (const QString& name : dir.entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name)) {
            const QImage img(dir.filePath(name));
            if (img.isNull()) continue;
            const QImage g = drawingOf(img).scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            std::printf("%s", name.toLocal8Bit().constData());
            for (int y = 0; y < g.height(); ++y)
                for (int x = 0; x < g.width(); ++x) std::printf(" %d", 255 - qGray(g.pixel(x, y)));
            std::printf("\n");
        }
        return 0;
    }
    if (!std::strcmp(argv[1], "--grey") && argc >= 4) {
        const QImage img(QString::fromLocal8Bit(argv[2]));
        if (img.isNull()) return 1;
        return drawingOf(img).save(QString::fromLocal8Bit(argv[3])) ? 0 : 1;
    }
    loadDiagramFonts();
    const bool setMode = !std::strcmp(argv[1], "--set");
    if ((setMode || !std::strcmp(argv[1], "--measure")) && argc >= 5) {
        const QString out = QString::fromLocal8Bit(argv[2]);
        std::string shapeName = argv[3];
        QDir().mkpath(out);
        // Card FORMUSE: BASE@nurbs, and a base's named loops.
        const bool nurbs = shapeName.size() > 6 && shapeName.compare(shapeName.size() - 6, 6, "@nurbs") == 0;
        const std::string baseName = nurbs ? shapeName.substr(0, shapeName.size() - 6) : shapeName;
        auto shape = dn::form::testShape(baseName);
        std::vector<dn::form::BaseLoop> loops = dn::form::testShapeLoops(baseName);
        std::string spec = dn::form::testShapeSpec(baseName);
        int base = -1;
        if (const char* b = std::getenv("DNURBS_FORMUSE_BASE")) base = std::atoi(b);
        if (base == 0) loops.clear(), spec.clear();
        bool mergeBase = true;
        if (const char* mg = std::getenv("DNURBS_FORMFIX_MERGE")) mergeBase = std::atoi(mg) != 0;
        if (nurbs && shape) {
            std::string why;
            if (const ON_SubD* sd = ON_SubD::Cast(shape.get())) shape = dn::form::baseAsNurbs(*sd, 0.001, why, mergeBase);
            loops.clear();
            spec.clear();
            base = 0;
        }
        if (setMode) shapeName = baseName;
        if (!shape) {
            std::fprintf(stderr, "no test shape %s\n", shapeName.c_str());
            return 1;
        }
        int bad = 0;
        for (int i = 4; i < argc; ++i) {
            // An id, or a language JSON file (a draft tried before it goes into the library: named by its file).
            std::string id = argv[i], token = argv[i];
            if (QString::fromStdString(id).endsWith(QStringLiteral(".json"))) {
                QFile jf(QString::fromStdString(id));
                if (!jf.open(QIODevice::ReadOnly)) {
                    std::printf("%s: cannot be read\n", id.c_str());
                    ++bad;
                    continue;
                }
                token = jf.readAll().toStdString();
                id = QFileInfo(QString::fromStdString(id)).completeBaseName().toStdString();
            }
            const dn::form::LanguageRun run = dn::form::runLanguage(*shape, token, 0.001, pv::kStepSeconds * slow, pv::kRunSeconds * slow, nullptr, {},
                                                                    loops.empty() ? nullptr : &loops, base, spec, mergeBase);
            const pv::Meta meta = pv::metaOf(run, pv::languageHash(id));
            const QString stem = out + u'/' + QString::fromStdString(id + (setMode ? "@" : "_") + shapeName);
            if (meta.made) {
                QImage img = diagramImage(dn::buildDiagram(pv::previewRequest(run)), setMode ? pv::kSetScale : pv::kPreviewScale);
                if (setMode && !img.isNull()) img = img.convertToFormat(QImage::Format_Indexed8, Qt::ThresholdDither | Qt::AvoidDither);  // a palette: about a third of the bytes
                if (img.isNull() || !img.save(stem + QStringLiteral(".png"))) ++bad;
            } else {
                ++bad;
            }
            QFile f(stem + QStringLiteral(".json"));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QByteArray::fromStdString(pv::metaJson(meta)));
            std::printf("%s %s: %d/%d steps, fit %d/%d, %.1f s%s\n", id.c_str(), shapeName.c_str(), meta.done, meta.steps, meta.passed, meta.total, meta.seconds,
                        meta.made ? "" : (" not made: " + meta.why).c_str());
            if (std::getenv("DNURBS_PREVIEW_REPORT")) std::printf("%s%s\n", run.report.c_str(), dn::form::baseText(run).c_str());  // each step, for a draft being tuned
            std::fflush(stdout);
        }
        return bad ? 1 : 0;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(out);
    std::vector<std::string> ids;
    for (int i = 2; i < argc; ++i) ids.push_back(argv[i]);
    if (ids.empty()) ids = pv::previewIds();
    const auto box = dn::form::testShape("box");
    if (!box) {
        std::fprintf(stderr, "the test box could not be made\n");
        return 1;
    }
    int bad = 0;
    for (const std::string& id : ids) {
        std::string why;
        const std::string hash = pv::languageHash(id, &why);
        if (hash.empty()) {
            std::printf("%s: not a language: %s\n", id.c_str(), why.c_str());
            ++bad;
            continue;
        }
        const dn::form::LanguageRun run = dn::form::runLanguage(*box, id, 0.001, pv::kStepSeconds * slow, pv::kRunSeconds * slow);
        const pv::Meta meta = pv::metaOf(run, hash);
        if (!meta.made) {
            std::printf("%s: not made: %s\n", id.c_str(), run.why.c_str());
            ++bad;
            continue;
        }
        const dn::DiagramSheet sheet = dn::buildDiagram(pv::previewRequest(run));
        const QImage img = diagramImage(sheet, pv::kPreviewScale);
        const QString png = out + u'/' + QString::fromStdString(id) + QStringLiteral(".png");
        if (img.isNull() || !img.save(png)) {
            std::printf("%s: the picture was not written\n", id.c_str());
            ++bad;
            continue;
        }
        QFile f(out + u'/' + QString::fromStdString(id) + QStringLiteral(".json"));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            ++bad;
            continue;
        }
        f.write(QByteArray::fromStdString(pv::metaJson(meta)));
        std::printf("%s: %d/%d steps, fit %d/%d, %.1f s\n", id.c_str(), meta.done, meta.steps, meta.passed, meta.total, meta.seconds);
        std::fflush(stdout);
    }
    return bad ? 1 : 0;
}

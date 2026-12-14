// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): draws the diagram engine's built-in examples to files, without a window.
// Usage: dnurbs_diagram_render OUTDIR [six|curved|section|plan|kinds|all]   (kinds: card 42B)
// Writes NAME.svg, NAME.pdf and NAME.png (2x) per set and prints the checks.
// dnurbs_diagram_render OUTDIR compare LEFT.png RIGHT.png OUT.png "left label" "right label": the two side by side, the
// same height, labelled (the acceptance comparisons; nothing of them is committed).
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <cstdio>

#include "DiagramPaint.h"
#include "core/Diagram.h"
#include "core/File3dm.h"
#include "core/Document.h"
#include "core/arch/StyleSheet.h"

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [six|curved|section|plan|all]\n", argv[0]);
        return 2;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    const QString which = argc > 2 ? QString::fromLocal8Bit(argv[2]) : QStringLiteral("all");
    QDir().mkpath(out);
    if (which == u"compare" && argc >= 8) {
        QImage a(QString::fromLocal8Bit(argv[3])), b(QString::fromLocal8Bit(argv[4]));
        if (a.isNull() || b.isNull()) return 1;
        const int h = std::max(a.height(), b.height());
        a = a.scaledToHeight(h, Qt::SmoothTransformation);
        b = b.scaledToHeight(h, Qt::SmoothTransformation);
        const int pad = 40, head = 70;
        QImage c(a.width() + b.width() + 3 * pad, h + head + pad, QImage::Format_RGB32);
        c.fill(QColor(236, 236, 232));
        QPainter p(&c);
        p.drawImage(pad, head, a);
        p.drawImage(2 * pad + a.width(), head, b);
        QFont f;
        f.setPixelSize(30);
        p.setFont(f);
        p.setPen(QColor(40, 40, 40));
        p.drawText(pad, 48, QString::fromLocal8Bit(argv[6]));
        p.drawText(2 * pad + a.width(), 48, QString::fromLocal8Bit(argv[7]));
        p.end();
        return c.save(QString::fromLocal8Bit(argv[5])) ? 0 : 1;
    }
    std::printf("fonts: %d from %s\n", loadDiagramFonts(), qPrintable(diagramFontsFolder()));
    // Card 59D: a style comparison sheet (core/arch/StyleSheet.h) without a window, for looking at styles:
    // dnurbs_diagram_render OUTDIR styles NAME WIDTH DEPTH HEIGHT DETAIL [UNITS] STYLE... (metres; DETAIL simple, full or
    // mass; UNITS mm (default) or m). Writes NAME.png. Nothing of it is committed.
    if (which == u"styles" && argc >= 9) {
        const QString name = QString::fromLocal8Bit(argv[3]);
        const double W = std::atof(argv[4]), D = std::atof(argv[5]), H = std::atof(argv[6]);
        const std::string detail = argv[7];
        int first = 8;
        dn::Document doc;
        double m = 1000;
        if (std::string(argv[8]) == "m" || std::string(argv[8]) == "mm") {
            if (std::string(argv[8]) == "m") doc.setUnits(ON::LengthUnitSystem::Meters), m = 1;
            first = 9;
        }
        std::vector<std::string> styles;
        for (int i = first; i < argc; ++i) styles.push_back(argv[i]);
        ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),     ON_3dPoint(W * m, 0, 0),     ON_3dPoint(W * m, D * m, 0),     ON_3dPoint(0, D * m, 0),
                           ON_3dPoint(0, 0, H * m), ON_3dPoint(W * m, 0, H * m), ON_3dPoint(W * m, D * m, H * m), ON_3dPoint(0, D * m, H * m)};
        std::vector<std::shared_ptr<const ON_Geometry>> masses{std::shared_ptr<const ON_Geometry>(ON_BrepBox(c))};
        dn::arch::style::SheetResult sr;
        std::string why;
        if (!dn::arch::style::styleSheet(masses, styles, &doc, sr, why, detail)) {
            std::printf("styles: %s\n", why.c_str());
            return 1;
        }
        dn::DiagramRequest rq;
        rq.steps = sr.steps;
        rq.metersPerUnit = 1 / m;
        rq.style = &dn::arch::style::sheetDiagramStyle();
        rq.columns = std::min<int>(4, int(sr.steps.size()));
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        QString w;
        if (!writeDiagramFile(sh, out + u'/' + name + QStringLiteral(".png"), &w)) {
            std::printf("styles: %s\n", qPrintable(w));
            return 1;
        }
        std::printf("%s: %zu tiles, %lld faces\n", qPrintable(name), sr.steps.size(), sr.faces);
        for (const auto& n : sr.notes) std::printf("  note: %s\n", n.c_str());
        return 0;
    }
    int bad = 0;
    auto run = [&](const QString& name, dn::DiagramRequest rq) {
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
        for (const QString& ext : {QStringLiteral("svg"), QStringLiteral("pdf"), QStringLiteral("png")}) {
            QString why;
            if (!writeDiagramFile(sh, out + u'/' + name + u'.' + ext, &why)) {
                std::printf("%s.%s: %s\n", qPrintable(name), qPrintable(ext), qPrintable(why));
                ++bad;
            }
        }
        std::printf("%s: %zu tiles, scale %.3f, checks %s\n", qPrintable(name), sh.tiles.size(), sh.scale, c.ok() ? "ok" : "FAILED");
        for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
        for (const auto& n : sh.notes) std::printf("  note: %s\n", n.c_str());
        if (!c.ok()) ++bad;
    };
    if (which == u"six" || which == u"all") {
        dn::DiagramRequest rq;
        rq.steps = dn::diagramSixStepExample();
        run(QStringLiteral("six_steps"), rq);
    }
    if (which == u"curved" || which == u"all") {
        dn::DiagramRequest rq;
        rq.steps = dn::diagramCurvedRoofExample();
        run(QStringLiteral("curved_roof"), rq);
    }
    if (which == u"section" || which == u"all") {
        dn::DiagramRequest rq;
        auto steps = dn::diagramCurvedRoofExample();
        rq.steps = {steps[3], steps[5]};
        rq.steps[0].title = "SECTION  剖面";
        rq.steps[0].caption = "剖在缺口北侧：拱顶与卵石";
        rq.steps[1].title = "SECTION  剖面";
        rq.steps[1].caption = "同一剖切，功能分色";
        rq.view.kind = dn::DiagramViewKind::Section;
        rq.view.section = ON_Plane(ON_3dPoint(15, 34, 0), ON_3dVector(0, -1, 0));
        rq.columns = 2;
        run(QStringLiteral("curved_section"), rq);
    }
    if (which == u"plan" || which == u"all") {
        dn::DiagramRequest rq;
        auto steps = dn::diagramSixStepExample();
        rq.steps = {steps[2], steps[5]};
        rq.view.kind = dn::DiagramViewKind::Plan;
        rq.columns = 2;
        run(QStringLiteral("six_steps_plan"), rq);
    }
    // Card 42B: the other kinds, from the six-step model and a six-storey building.
    if (which == u"kinds" || which == u"all") {
        {
            dn::DiagramRequest rq;
            auto six = dn::diagramSixStepExample();
            rq.steps = {six[5]};
            rq.steps[0].title = "EXPLODE  爆炸轴测";
            rq.steps[0].caption = "按楼层拉开：底层商业与公共，上面住宅";
            rq.kind = dn::DiagramKind::Exploded;
            run(QStringLiteral("exploded_six"), rq);
        }
        {
            dn::DiagramRequest rq;
            rq.steps = {dn::diagramTowerExample("structure")};
            rq.steps[0].title = "LAYERS  逐层";
            rq.steps[0].caption = "六层按楼层拉开，虚线对位";
            rq.kind = dn::DiagramKind::Exploded;
            run(QStringLiteral("exploded_tower"), rq);
            rq.explodeDetail = "full";  // card 42D: every part (the default draws each floor simply)
            run(QStringLiteral("exploded_tower_full"), rq);
        }
        {
            dn::DiagramRequest rq;
            rq.steps = {dn::diagramTowerExample("spaces")};
            rq.kind = dn::DiagramKind::ProgramStack;
            run(QStringLiteral("stack_tower"), rq);
        }
        {
            dn::DiagramRequest rq;
            rq.steps = {dn::diagramTowerExample("structure")};
            rq.kind = dn::DiagramKind::SectionPerspective;
            rq.view.kind = dn::DiagramViewKind::Section;
            rq.view.section = ON_Plane(ON_3dPoint(12, 8.6, 0), -ON_3dVector::YAxis);
            run(QStringLiteral("section_tower"), rq);
        }
        {
            dn::DiagramRequest rq;
            auto six = dn::diagramSixStepExample();
            rq.steps = {six[5]};
            rq.steps[0].title = "SECTION  剖透视";
            rq.steps[0].caption = "剖过庭院，往北看";
            rq.kind = dn::DiagramKind::SectionPerspective;
            run(QStringLiteral("section_six"), rq);
        }
    }
    return bad ? 1 : 0;
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): see DiagramPaint.h.
#include "DiagramPaint.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>

#include "core/Diagram.h"

namespace {

QString g_fontsFolder;

QColor qcolor(const dn::DiagramColor& c, double alpha)
{
    return QColor(c.r, c.g, c.b, std::clamp(int(std::lround(alpha * 255)), 0, 255));
}

QPainterPath pathOf(const dn::DiagramItem& it, bool close)
{
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    for (const auto& r : it.rings) {
        if (r.empty()) continue;
        path.moveTo(r[0].x, r[0].y);
        for (size_t i = 1; i < r.size(); ++i) path.lineTo(r[i].x, r[i].y);
        if (close) path.closeSubpath();
    }
    return path;
}

QPen penOf(const dn::DiagramItem& it)
{
    QPen pen(qcolor(it.strokeColor, it.strokeOpacity * it.opacity));
    pen.setWidthF(it.width);
    pen.setCapStyle(it.round ? Qt::RoundCap : Qt::FlatCap);
    pen.setJoinStyle(Qt::RoundJoin);
    if (!it.dash.empty() && it.width > 0) {
        QList<qreal> pattern;
        for (double d : it.dash) pattern << d / it.width;
        pen.setDashPattern(pattern);
    }
    return pen;
}

}  // namespace

int loadDiagramFonts()
{
    static int added = -1;
    if (added >= 0) return added;
    added = 0;
    QStringList places;
    if (const QByteArray env = qgetenv("DNURBS_FONTS_DIR"); !env.isEmpty()) places << QString::fromLocal8Bit(env);
    if (QCoreApplication::instance()) {
        const QString app = QCoreApplication::applicationDirPath();
        places << app + QStringLiteral("/../Resources/fonts") << app + QStringLiteral("/fonts");
    }
#ifdef DNURBS_SOURCE_FONTS
    places << QStringLiteral(DNURBS_SOURCE_FONTS);
#endif
    for (const QString& dir : places) {
        QDir d(dir);
        const QStringList files = d.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")}, QDir::Files);
        if (files.isEmpty()) continue;
        for (const QString& f : files)
            if (QFontDatabase::addApplicationFont(d.filePath(f)) >= 0) ++added;
        g_fontsFolder = QFileInfo(dir).canonicalFilePath();
        break;
    }
    return added;
}

QString diagramFontsFolder() { return g_fontsFolder; }

void paintDiagram(QPainter& p, const dn::DiagramSheet& sheet)
{
    loadDiagramFonts();
    const dn::DiagramStyle& st = sheet.style ? *sheet.style : dn::diagramStyle();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.fillRect(QRectF(0, 0, sheet.width, sheet.height), qcolor(st.color("paper"), 1));
    const QStringList families = {QString::fromStdString(st.fontLatin), QString::fromStdString(st.fontCjk)};
    for (const auto& tile : sheet.tiles)
        for (const auto& it : tile.items) {
            switch (it.kind) {
            case dn::DiagramItem::Kind::Polygon:
            case dn::DiagramItem::Kind::Polyline: {
                const bool closed = it.kind == dn::DiagramItem::Kind::Polygon;
                const QPainterPath path = pathOf(it, closed);
                if (closed && it.fill) p.fillPath(path, qcolor(it.fillColor, it.fillOpacity * it.opacity));
                if (it.stroke) p.strokePath(path, penOf(it));
                break;
            }
            case dn::DiagramItem::Kind::Circle: {
                p.setPen(it.stroke ? penOf(it) : QPen(Qt::NoPen));
                p.setBrush(it.fill ? QBrush(qcolor(it.fillColor, it.fillOpacity * it.opacity)) : QBrush(Qt::NoBrush));
                p.drawEllipse(QPointF(it.center.x, it.center.y), it.radius, it.radius);
                break;
            }
            case dn::DiagramItem::Kind::Text: {
                if (it.text.empty()) break;
                QFont f;
                f.setFamilies(families);
                f.setPointSizeF(it.size);  // the devices are set to 72 dpi: a point is a drawing unit
                f.setWeight(QFont::Weight(std::clamp(int(it.weight), 100, 900)));
                f.setHintingPreference(QFont::PreferNoHinting);
                p.setFont(f);
                p.setPen(qcolor(it.fillColor, it.opacity));
                const QString text = QString::fromStdString(it.text);
                double x = it.center.x;
                if (it.anchorEnd) x -= QFontMetricsF(f, p.device()).horizontalAdvance(text);
                if (it.letterSpacing <= 0) {
                    p.drawText(QPointF(x, it.center.y), text);
                    break;
                }
                // Letter spacing as SVG has it: each character, then the spacing (Qt's own font spacing does not follow
                // the painter's scale).
                const QFontMetricsF fm(f, p.device());
                for (const char32_t cp : text.toUcs4()) {
                    const QString ch = QString::fromUcs4(&cp, 1);
                    p.drawText(QPointF(x, it.center.y), ch);
                    x += fm.horizontalAdvance(ch) + it.letterSpacing;
                }
                break;
            }
            }
        }
}

QImage diagramImage(const dn::DiagramSheet& sheet, double scale)
{
    QImage img(int(std::ceil(sheet.width * scale)), int(std::ceil(sheet.height * scale)), QImage::Format_ARGB32_Premultiplied);
    // 72 dots per inch, so a font's point is one drawing unit (the painter's scale makes it `scale` pixels).
    const int dpm = int(std::lround(72.0 / 0.0254));
    img.setDotsPerMeterX(dpm);
    img.setDotsPerMeterY(dpm);
    img.fill(Qt::white);
    QPainter p(&img);
    p.scale(scale, scale);
    paintDiagram(p, sheet);
    p.end();
    return img;
}

bool writeDiagramFile(const dn::DiagramSheet& sheet, const QString& path, QString* why)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == u"svg") {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (why) *why = f.errorString();
            return false;
        }
        const std::string svg = dn::diagramSvg(sheet);
        f.write(svg.data(), qint64(svg.size()));
        return true;
    }
    if (ext == u"pdf") {
        QPdfWriter pdf(path);
        pdf.setResolution(72);
        pdf.setPageSize(QPageSize(QSizeF(sheet.width, sheet.height), QPageSize::Point, QString(), QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
        pdf.setTitle(QStringLiteral("Sophicfire diagram"));
        pdf.setCreator(QStringLiteral("Sophicfire"));
        QPainter p;
        if (!p.begin(&pdf)) {
            if (why) *why = QStringLiteral("the PDF could not be written");
            return false;
        }
        paintDiagram(p, sheet);
        p.end();
        return true;
    }
    if (ext == u"png") {
        const QImage img = diagramImage(sheet, 2);
        if (!img.save(path, "PNG")) {
            if (why) *why = QStringLiteral("the picture could not be written");
            return false;
        }
        return true;
    }
    if (why) *why = QStringLiteral("give a .svg, .pdf or .png file");
    return false;
}

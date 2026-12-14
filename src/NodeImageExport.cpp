// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEIMG (docs/commands/node_image_export.md): the node graph as a PNG, SVG or PDF picture, and the Export Image
// dialog. The drawing itself is NodeCanvas::paintImage (full detail, white, no grid); this file sizes the page, picks
// the device and writes the file.
#include "NodeImageExport.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSvgGenerator>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "NodeEditor.h"

namespace nodeimg {

namespace {
// The largest PNG written: a side and a pixel count (a bigger one is drawn at a smaller scale, and says so).
constexpr double kMaxSide = 16000, kMaxPixels = 120e6;

// Dots per inch the canvas measures its fonts in (72 on a Mac), so text takes the same room in the picture as on screen.
double canvasDpi(NodeCanvas* c)
{
    const int dpi = c && c->viewport() ? c->viewport()->logicalDpiX() : 72;
    return dpi > 0 ? dpi : 72;
}

struct Page {
    std::vector<dn::nodes::NodeId> nodes;
    QRectF source;  // scene rectangle, margin included
};

std::optional<Page> pageOf(NodeCanvas* c, const Options& o, QString* why)
{
    Page pg;
    pg.nodes = c->imageNodes(o.scope, why);
    if (pg.nodes.empty()) return std::nullopt;
    const double m = std::clamp(o.margin, 0.0, 2000.0);
    pg.source = c->imageRect(pg.nodes).adjusted(-m, -m, m, m);
    if (!(pg.source.width() > 0 && pg.source.height() > 0)) {
        if (why) *why = QStringLiteral("nothing to draw");
        return std::nullopt;
    }
    return pg;
}
}  // namespace

std::optional<Format> formatFrom(const QString& word)
{
    QString w = word.trimmed().toLower();
    if (w.startsWith(u'.')) w = w.mid(1);
    if (w == u"png") return Format::Png;
    if (w == u"svg") return Format::Svg;
    if (w == u"pdf") return Format::Pdf;
    return std::nullopt;
}

QString suffixOf(Format f) { return f == Format::Svg ? QStringLiteral("svg") : f == Format::Pdf ? QStringLiteral("pdf") : QStringLiteral("png"); }

QString tempPath(Format f)
{
    return QDir::temp().filePath(QStringLiteral("sophicfire-nodes-%1.%2").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")), suffixOf(f)));
}

QImage render(NodeCanvas* canvas, const Options& o, Result* info)
{
    Result local;
    Result& r = info ? *info : local;
    QString why;
    const auto pg = pageOf(canvas, o, &why);
    if (!pg) {
        r.error = why;
        return {};
    }
    double scale = o.width > 0 ? double(o.width) / pg->source.width() : o.scale;
    if (!(scale > 0)) scale = 1;
    const double wanted = scale;
    scale = std::min({scale, kMaxSide / pg->source.width(), kMaxSide / pg->source.height(),
                      std::sqrt(kMaxPixels / (pg->source.width() * pg->source.height()))});
    if (scale < wanted - 1e-9)
        r.notes << QStringLiteral("the picture would have been too big: drawn at scale %1 instead of %2").arg(scale, 0, 'g', 3).arg(wanted, 0, 'g', 3);
    const QSize px(std::max(1, int(std::ceil(pg->source.width() * scale))), std::max(1, int(std::ceil(pg->source.height() * scale))));
    QImage img(px, QImage::Format_ARGB32_Premultiplied);
    const int dpm = int(std::lround(canvasDpi(canvas) / 0.0254));
    img.setDotsPerMeterX(dpm);
    img.setDotsPerMeterY(dpm);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.scale(scale, scale);
    p.translate(-pg->source.topLeft());
    canvas->paintImage(&p, pg->source, pg->nodes);
    p.end();
    r.ok = true;
    r.size = px;
    r.scale = scale;
    r.source = pg->source;
    r.nodes = int(pg->nodes.size());
    return img;
}

Result write(NodeCanvas* canvas, const Options& o, const QString& pathIn)
{
    Result r;
    QString path = pathIn.trimmed().isEmpty() ? tempPath(o.format) : pathIn.trimmed();
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    if (QFileInfo(path).suffix().toLower() != suffixOf(o.format)) path += u'.' + suffixOf(o.format);
    path = QFileInfo(path).absoluteFilePath();
    if (!QFileInfo(QFileInfo(path).absolutePath()).isDir()) {
        r.error = QStringLiteral("there is no folder %1").arg(QFileInfo(path).absolutePath());
        return r;
    }
    r.path = path;
    if (o.format == Format::Png) {
        const QImage img = render(canvas, o, &r);
        if (img.isNull()) return r;
        r.ok = img.save(path, "PNG");
        if (!r.ok) r.error = QStringLiteral("the picture could not be written to %1").arg(path);
        return r;
    }
    QString why;
    const auto pg = pageOf(canvas, o, &why);
    if (!pg) {
        r.error = why;
        return r;
    }
    const double dpi = canvasDpi(canvas);
    const QSizeF units = pg->source.size();
    r.source = pg->source;
    QPainter p;
    QSvgGenerator svg;
    QPdfWriter* pdf = nullptr;
    if (o.format == Format::Svg) {
        svg.setFileName(path);
        svg.setSize(units.toSize());
        svg.setViewBox(QRectF(QPointF(0, 0), units));
        svg.setResolution(int(dpi));
        svg.setTitle(QStringLiteral("Sophicfire node graph"));
        svg.setDescription(QStringLiteral("Drawn by Sophicfire's node editor"));
        if (!p.begin(&svg)) {
            r.error = QStringLiteral("the SVG could not be written to %1").arg(path);
            return r;
        }
    } else {
        pdf = new QPdfWriter(path);
        pdf->setResolution(int(dpi));
        // One canvas unit is one device dot: the page is the drawing's size at the canvas's dots per inch.
        pdf->setPageSize(QPageSize(QSizeF(units.width() * 72.0 / dpi, units.height() * 72.0 / dpi), QPageSize::Point, QString(), QPageSize::ExactMatch));
        pdf->setPageMargins(QMarginsF(0, 0, 0, 0));
        pdf->setTitle(QStringLiteral("Sophicfire node graph"));
        pdf->setCreator(QStringLiteral("Sophicfire"));
        if (!p.begin(pdf)) {
            delete pdf;
            r.error = QStringLiteral("the PDF could not be written to %1").arg(path);
            return r;
        }
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(-pg->source.topLeft());
    canvas->paintImage(&p, pg->source, pg->nodes);
    p.end();
    delete pdf;
    if (o.format == Format::Svg) {
        // The system's own UI font has a private name (".AppleSystemUIFont") that other programs do not know: they fell
        // back to a serif. Named as a font stack that comes to the same sans-serif face there.
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            QString text = QString::fromUtf8(f.readAll());
            f.close();
            static const QRegularExpression privateFamily(QStringLiteral("font-family=\"\\.[^\"]*\""));
            text.replace(privateFamily, QStringLiteral("font-family=\"-apple-system, BlinkMacSystemFont, 'Helvetica Neue', Helvetica, Arial, sans-serif\""));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(text.toUtf8());
        }
    }
    r.ok = QFileInfo(path).size() > 0;
    if (!r.ok) r.error = QStringLiteral("nothing was written to %1").arg(path);
    r.size = units.toSize();
    r.nodes = int(pg->nodes.size());
    return r;
}

bool exportDialog(NodeEditorWindow* editor, const NodeCanvas::ImageScope& scope)
{
    NodeCanvas* canvas = editor ? editor->canvas() : nullptr;
    if (!canvas) return false;
    QDialog d(editor);
    d.setWindowTitle(qtr("Export Image"));
    d.setObjectName(QStringLiteral("nodeImageDialog"));
    auto* form = new QFormLayout(&d);
    auto* format = new QComboBox(&d);
    format->setObjectName(QStringLiteral("nodeImageFormat"));
    format->addItem(qtr("PNG picture"), int(Format::Png));
    format->addItem(qtr("SVG (text stays text)"), int(Format::Svg));
    format->addItem(qtr("PDF"), int(Format::Pdf));
    auto* size = new QComboBox(&d);
    size->setObjectName(QStringLiteral("nodeImageSize"));
    size->addItem(qtr("×1"), 1);
    size->addItem(qtr("×2"), 2);
    size->addItem(qtr("×4"), 4);
    size->addItem(qtr("Width in pixels"), 0);
    size->setCurrentIndex(1);
    auto* width = new QSpinBox(&d);
    width->setObjectName(QStringLiteral("nodeImageWidth"));
    width->setRange(200, int(kMaxSide));
    width->setValue(3000);
    width->setSuffix(QStringLiteral(" px"));
    width->setEnabled(false);
    auto* what = new QComboBox(&d);
    what->setObjectName(QStringLiteral("nodeImageScope"));
    what->addItem(qtr("Whole graph"), QStringLiteral("all"));
    if (!canvas->selectedNodes().empty()) what->addItem(qtr("Selected nodes (%1)", int(canvas->selectedNodes().size())), QStringLiteral("selected"));
    for (const dn::nodes::Group& g : editor->graph().groups())
        what->addItem(qtr("Frame: %1", QString::fromStdString(g.name)), QStringLiteral("group:%1").arg(g.id));
    if (scope.kind == NodeCanvas::ImageScope::Selected) what->setCurrentIndex(std::max(0, what->findData(QStringLiteral("selected"))));
    if (scope.kind == NodeCanvas::ImageScope::Group) what->setCurrentIndex(std::max(0, what->findData(QStringLiteral("group:%1").arg(scope.group))));
    auto* margin = new QSpinBox(&d);
    margin->setObjectName(QStringLiteral("nodeImageMargin"));
    margin->setRange(0, 400);
    margin->setValue(40);
    auto sizeRow = [&] {
        const bool png = format->currentData().toInt() == int(Format::Png);
        size->setEnabled(png);
        width->setEnabled(png && size->currentData().toInt() == 0);
    };
    QObject::connect(format, &QComboBox::currentIndexChanged, &d, sizeRow);
    QObject::connect(size, &QComboBox::currentIndexChanged, &d, sizeRow);
    form->addRow(qtr("Format"), format);
    form->addRow(qtr("Size"), size);
    form->addRow(qtr("Width"), width);
    form->addRow(qtr("Draw"), what);
    form->addRow(qtr("Margin"), margin);
    auto* note = new QLabel(qtr("Drawn in full detail whatever the zoom: every port's name and value, slider values, frame notes."), &d);
    note->setWordWrap(true);
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    buttons->button(QDialogButtonBox::Ok)->setText(qtr("Export..."));
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(buttons);
    if (d.exec() != QDialog::Accepted) return false;

    Options o;
    o.format = Format(format->currentData().toInt());
    o.scale = std::max(1, size->currentData().toInt());
    o.width = o.format == Format::Png && size->currentData().toInt() == 0 ? width->value() : 0;
    o.margin = margin->value();
    const QString pick = what->currentData().toString();
    if (pick == u"selected") o.scope.kind = NodeCanvas::ImageScope::Selected;
    else if (pick.startsWith(QStringLiteral("group:"))) {
        o.scope.kind = NodeCanvas::ImageScope::Group;
        o.scope.group = pick.mid(6);
    }
    const QString ext = suffixOf(o.format);
    QString folder = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (folder.isEmpty()) folder = QDir::homePath();
    const QString filter = o.format == Format::Png ? qtr("PNG pictures (*.png)") : o.format == Format::Svg ? qtr("SVG pictures (*.svg)") : qtr("PDF files (*.pdf)");
    const QString path = QFileDialog::getSaveFileName(editor, qtr("Export Image"), QDir(folder).filePath(QStringLiteral("node-graph.") + ext), filter);
    if (path.isEmpty()) return false;
    const Result r = write(canvas, o, path);
    if (!r.ok) {
        editor->say(qtr("Could not export the image: %1", r.error));
        return false;
    }
    editor->say(o.format == Format::Png ? qtr("Node graph image saved to %1 (%2 × %3 pixels)", r.path, r.size.width(), r.size.height())
                                        : qtr("Node graph image saved to %1", r.path));
    return true;
}

}  // namespace nodeimg

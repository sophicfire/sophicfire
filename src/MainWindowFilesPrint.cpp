// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Files and printing (docs/commands/files_print.md): Duplicate, Rename, MoveTo (as a Mac document program has them),
// SaveAsTemplate and New Using Template, ExportWithOrigin's file window, Print (Cmd+P: DNURBS's own window, then the
// printer or a vector PDF) and PrintDisplay. The disk work and the sheets are in core (FileOps, Print).
#include "MainWindow.h"
#include "Language.h"

#include <cmath>
#include <cstring>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPageSize>
#include <QPrintDialog>
#include <QPrinter>
#include <QStackedWidget>
#include <QStandardPaths>

#include "PrintWindow.h"
#include "ViewportWidget.h"
#include "core/FileOps.h"
#include "core/Layouts.h"
#include "core/Print.h"

namespace {

// "Duplicate" -> ("duplicate", ""); "-Print PDF=a.pdf" -> ("print", "PDF=a.pdf").
std::pair<QString, QString> splitCommand(const QString& text)
{
    QString t = text.trimmed();
    if (t.startsWith(u'-')) t.remove(0, 1);
    const qsizetype sp = t.indexOf(u' ');
    if (sp < 0) return {t.toLower(), QString()};
    return {t.left(sp).toLower(), t.mid(sp + 1).trimmed()};
}

QString unquoted(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith(u'"') && s.endsWith(u'"')) s = s.mid(1, s.size() - 2);
    return s;
}

// "Key=Value" options, values possibly quoted ("PDF=\"/a b/c.pdf\" Colors=Black Landscape").
QHash<QString, QString> options(const QString& args)
{
    QHash<QString, QString> out;
    qsizetype i = 0;
    while (i < args.size()) {
        while (i < args.size() && args[i].isSpace()) ++i;
        if (i >= args.size()) break;
        const qsizetype start = i;
        bool quoted = false;
        while (i < args.size() && (quoted || !args[i].isSpace())) {
            if (args[i] == u'"') quoted = !quoted;
            ++i;
        }
        const QString word = args.mid(start, i - start);
        const qsizetype eq = word.indexOf(u'=');
        if (eq < 0) out.insert(word.toLower(), QString());
        else out.insert(word.left(eq).toLower(), unquoted(word.mid(eq + 1)));
    }
    return out;
}

// A sheet drawn on a painter whose device has `dpmm` dots per millimetre, the sheet's lower left at the device's
// lower left (the page's y goes up, the device's down).
void paintSheet(QPainter& p, const dn::PrintSheet& s, double dpmm)
{
    const double H = s.height;
    auto at = [&](const ON_2dPoint& q) { return QPointF(q.x * dpmm, (H - q.y) * dpmm); };
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (const dn::PrintImage& im : s.images) {
        const QImage img(im.rgb.data(), im.width, im.height, im.width * 3, QImage::Format_RGB888);
        const QRectF r(at(ON_2dPoint(im.rect.m_min.x, im.rect.m_max.y)), at(ON_2dPoint(im.rect.m_max.x, im.rect.m_min.y)));
        p.drawImage(r, img);
    }
    for (const dn::PrintPath& path : s.paths) {
        if (path.points.empty()) continue;
        const QColor c(path.color.Red(), path.color.Green(), path.color.Blue());
        QPainterPath pp(at(path.points[0]));
        for (size_t i = 1; i < path.points.size(); ++i) pp.lineTo(at(path.points[i]));
        if (path.closed || path.filled) pp.closeSubpath();
        if (path.filled) {
            p.fillPath(pp, c);
            continue;
        }
        QPen pen(c, path.width * dpmm, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.strokePath(pp, pen);
    }
    for (const dn::PrintText& t : s.texts) {
        QFont f(QStringLiteral("Helvetica"));
        f.setPixelSize(std::max(1, int(std::lround(t.height * dpmm / 0.72))));
        p.save();
        p.setFont(f);
        p.setPen(QColor(t.color.Red(), t.color.Green(), t.color.Blue()));
        p.translate(at(t.at));
        p.rotate(-t.angle * 180 / ON_PI);
        p.drawText(QPointF(0, 0), QString::fromStdString(t.text));
        p.restore();
    }
}

}  // namespace

void MainWindow::installFilesPrintHooks()
{
    // Templates (SaveAsTemplate, New Using Template): next to the settings when a settings folder is given (a test copy),
    // else in DNURBS's folder under Application Support.
    const QString settings = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !settings.isEmpty() ? settings
                                             : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Sophicfire");
    dn::setModelTemplateFolder(QDir(base).filePath(QStringLiteral("Templates")).toStdString());
}

bool MainWindow::ensureSavedFirst()
{
    if (!m_path.isEmpty()) return true;
    say(qtr("The model has not been saved yet: save it first."));
    runFileCommand(QStringLiteral("SaveAs"));
    return !m_path.isEmpty();
}

void MainWindow::setFileKeepingChanges(const QString& path)
{
    const bool changed = isWindowModified();
    setCurrentFile(path);
    setWindowModified(changed);
    watchModelFile(path);
}

bool MainWindow::runFilesPrintCommand(const QString& text)
{
    const auto [n, args] = splitCommand(text);
    if (n == u"duplicate") {
        // A copy in a new window, untitled ("<name> copy"); this one as it is. The copy's undo starts empty.
        {
            std::vector<ON_3dmView> views;
            for (auto* v : m_viewports)
                if (v != m_pageView) views.push_back(v->namedView(v->title()));
            m_doc.setViewportViews(std::move(views));
        }
        const QString stem = m_path.isEmpty() ? windowTitle().remove(QStringLiteral("[*]")) : QFileInfo(m_path).completeBaseName();
        MainWindow* w = newWindow();
        std::string error;
        w->m_loading = true;
        const bool ok = dn::copyDocument(m_doc, w->m_doc, &error);
        w->m_loading = false;
        w->flushLoadRefresh();
        if (!ok) {
            say(qtr("Could not duplicate: %1").arg(QString::fromStdString(error)));
            w->setWindowModified(false);
            w->close();
            return true;
        }
        w->m_doc.clearUndo();
        w->restoreViewportCameras();
        w->m_suggestedName = qtr("%1 copy").arg(stem);
        w->setWindowTitle(w->m_suggestedName + QStringLiteral("[*]"));
        w->setWindowModified(false);
        w->say(qtr("Duplicate of %1 (not saved yet)").arg(stem));
        say(qtr("Duplicate: a copy named \"%1\" opened in a window of its own, not saved yet. This model stays open as it is, and commands given here go on working on it.").arg(w->m_suggestedName));  // card 77N
        return true;
    }
    if (n == u"rename") {
        if (!ensureSavedFirst()) return true;
        QString name = unquoted(args);
        if (name.isEmpty()) {
            bool ok = false;
            name = QInputDialog::getText(this, qtr("Rename"), qtr("New name:"), QLineEdit::Normal, QFileInfo(m_path).fileName(), &ok);
            if (!ok || name.trimmed().isEmpty()) return true;
        }
        std::string to, error;
        if (!dn::renameModelFile(m_path.toStdString(), name.toStdString(), to, &error)) {
            say(qtr("Could not rename %1: %2").arg(QFileInfo(m_path).fileName(), QString::fromStdString(error)));
            return true;
        }
        const QString was = QFileInfo(m_path).fileName();
        setFileKeepingChanges(QString::fromStdString(to));
        say(qtr("Renamed %1 to %2").arg(was, QFileInfo(m_path).fileName()));
        return true;
    }
    if (n == u"moveto") {
        if (!ensureSavedFirst()) return true;
        QString folder = unquoted(args);
        if (folder.isEmpty()) {
            folder = QFileDialog::getExistingDirectory(this, qtr("Move To"), QFileInfo(m_path).path());
            if (folder.isEmpty()) return true;
        }
        std::string to, error;
        if (!dn::moveModelFile(m_path.toStdString(), folder.toStdString(), to, &error)) {
            say(qtr("Could not move %1: %2").arg(QFileInfo(m_path).fileName(), QString::fromStdString(error)));
            return true;
        }
        setFileKeepingChanges(QString::fromStdString(to));
        say(qtr("Moved %1 to %2").arg(QFileInfo(m_path).fileName(), QDir::toNativeSeparators(QFileInfo(m_path).path())));
        return true;
    }
    if (n == u"saveastemplate") {
        QString name = unquoted(args);
        if (name.isEmpty()) {
            bool ok = false;
            const QString suggested = m_path.isEmpty() ? qtr("My template") : QFileInfo(m_path).completeBaseName();
            name = QInputDialog::getText(this, qtr("Save As Template"), qtr("Template name:"), QLineEdit::Normal, suggested, &ok);
            if (!ok || name.trimmed().isEmpty()) return true;
            name = name.trimmed();
            if (!dn::modelTemplatePath(name.toStdString()).empty() &&
                QMessageBox::question(this, QStringLiteral("Sophicfire"), qtr("A template named %1 is there already. Replace it?").arg(name),
                                      QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
                return true;
        }
        {
            std::vector<ON_3dmView> views;
            for (auto* v : m_viewports)
                if (v != m_pageView) views.push_back(v->namedView(v->title()));
            m_doc.setViewportViews(std::move(views));
        }
        std::string path, error;
        if (!dn::saveAsTemplate(m_doc, name.toStdString(), &path, &error)) {
            say(qtr("Could not save the template: %1").arg(QString::fromStdString(error)));
            return true;
        }
        say(qtr("Saved the template %1 (File > New Using Template lists it)").arg(name));
        return true;
    }
    if (n == u"newusingtemplate") {
        const auto names = dn::modelTemplates();
        if (names.empty()) {
            say(qtr("No templates yet: SaveAsTemplate makes one from a model."));
            return true;
        }
        QString name = unquoted(args);
        if (name.isEmpty()) {
            QStringList list;
            for (const auto& t : names) list << QString::fromStdString(t);
            bool ok = false;
            name = QInputDialog::getItem(this, qtr("New Using Template"), qtr("Template:"), list, 0, false, &ok);
            if (!ok || name.isEmpty()) return true;
        }
        MainWindow* w = isBlank() ? this : newWindow();
        std::string error;
        w->m_loading = true;
        const bool ok = dn::newFromTemplate(w->m_doc, name.toStdString(), &error);
        w->m_loading = false;
        w->flushLoadRefresh();
        if (!ok) {
            say(qtr("Could not open the template %1: %2").arg(name, QString::fromStdString(error)));
            return true;
        }
        w->m_doc.clearUndo();
        w->restoreViewportCameras();
        w->setCurrentFile(QString());  // untitled: saving asks where
        w->say(qtr("New model from the template %1").arg(name));
        return true;
    }
    if (n == u"printdisplay") {
        // PrintDisplay [On|Off|Toggle] [Thickness=n]: every viewport shows print widths and colours.
        const auto o = options(args);
        dn::PrintDisplayState& st = dn::printDisplay();
        if (o.contains(QStringLiteral("thickness"))) {
            bool ok = false;
            const double t = o.value(QStringLiteral("thickness")).toDouble(&ok);
            if (ok && t > 0) st.thickness = std::clamp(t, 0.1, 20.0);
        }
        if (o.contains(QStringLiteral("on"))) st.on = true;
        else if (o.contains(QStringLiteral("off"))) st.on = false;
        else if (!o.contains(QStringLiteral("thickness")) || o.contains(QStringLiteral("toggle"))) st.on = !st.on;
        for (MainWindow* w : MainWindow::windows())
            for (auto* v : w->m_viewports) v->update();
        say(st.on ? qtr("PrintDisplay on: lines show their print widths and colours (Thickness %1).").arg(st.thickness)
                  : qtr("PrintDisplay off."));
        return true;
    }
    if (n == u"print") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        startPrint(args, !args.isEmpty() || text.trimmed().startsWith(u'-'));
        return true;
    }
    return false;
}

void MainWindow::exportWithOriginFinished()
{
    auto& req = dn::pendingExportWithOrigin();
    if (!req) return;
    const dn::ExportWithOriginRequest r = *req;
    req.reset();
    QString filter;
    QString path = QFileDialog::getSaveFileName(this, qtr("Export With Origin"), QString(),
                                                QStringLiteral("3DM (*.3dm);;STL (*.stl);;OBJ (*.obj)"), &filter);  // i18n: not shown
    if (path.isEmpty()) return;
    if (!path.contains(u'.')) path += filter.startsWith(u"STL") ? QStringLiteral(".stl") : filter.startsWith(u"OBJ") ? QStringLiteral(".obj") : QStringLiteral(".3dm");
    std::string report;
    dn::exportWithOrigin(m_doc, r.ids, r.base, path.toStdString(), report);
    say(QString::fromStdString(report));
}

dn::ShadedPicture MainWindow::shadedPictureMaker()
{
    return [this](const ON_Viewport& vp, const std::string& mode, int w, int h, std::vector<std::uint8_t>& rgb) {
        // A viewport of its own, never shown, looking as the printed view does, drawn at the picture's size.
        ViewportWidget tmp(vp.IsPerspectiveProjection() ? ViewportWidget::View::Perspective : ViewportWidget::View::Top,
                           QStringLiteral("Print"));
        tmp.setAttribute(Qt::WA_DontShowOnScreen);
        tmp.setDocument(&m_doc);
        if (auto m = ViewportWidget::displayModeNamed(QString::fromStdString(mode))) tmp.setDisplayMode(*m);
        const double k = 1000.0 / std::max(w, h);
        tmp.resize(std::max(1, int(std::lround(w * k))), std::max(1, int(std::lround(h * k))));
        ON_3dmView view;
        view.m_vp = vp;
        tmp.applyNamedView(view, false);
        ViewportWidget::CaptureOptions co;
        co.width = w;
        co.height = h;
        co.transparent = true;
        QString why;
        const QImage shot = tmp.capture(co, &why);
        if (shot.isNull()) {
            say(qtr("The shaded parts print as lines: %1").arg(why));
            return false;
        }
        QImage paper(shot.size(), QImage::Format_RGB888);
        paper.fill(Qt::white);
        {
            QPainter p(&paper);
            p.drawImage(0, 0, shot);
        }
        if (paper.width() != w || paper.height() != h) paper = paper.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        rgb.resize(size_t(w) * size_t(h) * 3);
        for (int y = 0; y < h; ++y) std::memcpy(rgb.data() + size_t(y) * size_t(w) * 3, paper.constScanLine(y), size_t(w) * 3);
        return true;
    };
}

void MainWindow::startPrint(const QString& args, bool typed)
{
    // The window, or (typed: -Print Target=Viewport|Page|AllPages Page=<name> Paper=A3 Landscape|Portrait Scale=1:50
    // Area=Window|Extents Colors=Display|Print|Black DPI=300 Margin=10 PDF=<file>) the choices as typed.
    QStringList pageNames;
    int currentPage = -1;
    for (size_t i = 0; i < m_doc.pages().size(); ++i) {
        pageNames << QString::fromStdString(m_doc.pages()[i].name);
        // The page shown (its tab chosen), else the model's viewports.
        if (m_doc.pages()[i].id == m_doc.currentPage() && m_viewStack && m_viewStack->currentWidget() == m_pageView) currentPage = int(i);
    }
    ViewportWidget* view = activeViewport();
    if (view == m_pageView || !view) {
        view = nullptr;
        for (auto* v : m_viewports)
            if (v != m_pageView && v->isVisible() && (!view || v->property("active").toBool())) view = v;
        if (!view && !m_viewports.isEmpty()) view = m_viewports.front();
    }
    if (!view) return;
    const ON_3dmView named = view->namedView(view->title());
    ON_BoundingBox selBox;
    for (dn::ObjectId id : m_doc.selected())
        if (const dn::Object* o = m_doc.find(id); o && ON_UuidIsNil(o->space)) o->geometry->GetBoundingBox(selBox, true);

    PrintWindow::Choice c;
    PrintWindow::Output out = PrintWindow::Output::Pdf;
    QString pdf;
    if (typed) {
        const auto o = options(args);
        c = PrintWindow::remembered();
        c.target = currentPage >= 0 ? PrintWindow::Target::Page : PrintWindow::Target::Viewport;
        c.page = std::max(currentPage, 0);
        const QString t = o.value(QStringLiteral("target")).toLower();
        if (t == u"viewport") c.target = PrintWindow::Target::Viewport;
        else if (t == u"page") c.target = PrintWindow::Target::Page;
        else if (t == u"allpages") c.target = PrintWindow::Target::AllPages;
        if (o.contains(QStringLiteral("page"))) {
            c.target = PrintWindow::Target::Page;
            c.page = int(pageNames.indexOf(o.value(QStringLiteral("page"))));
            if (c.page < 0) {
                say(qtr("Print: no page named %1").arg(o.value(QStringLiteral("page"))));
                return;
            }
        }
        if (o.contains(QStringLiteral("paper"))) c.paper = o.value(QStringLiteral("paper"));
        if (o.contains(QStringLiteral("landscape"))) c.landscape = true;
        if (o.contains(QStringLiteral("portrait"))) c.landscape = false;
        if (o.contains(QStringLiteral("scale"))) {
            const auto s = dn::parseScale(o.value(QStringLiteral("scale")).toStdString());
            c.options.modelPerPaper = s ? *s : 0;
        }
        const QString area = o.value(QStringLiteral("area")).toLower();
        if (area == u"window") c.options.area = dn::PrintArea::Window;
        else if (area == u"extents") c.options.area = dn::PrintArea::Extents;
        const QString colors = o.value(QStringLiteral("colors")).toLower();
        if (colors == u"display") c.options.colors = dn::PrintColors::Display;
        else if (colors == u"print") c.options.colors = dn::PrintColors::PrintColor;
        else if (colors == u"black" || colors == u"blackwhite") c.options.colors = dn::PrintColors::Black;
        if (o.contains(QStringLiteral("dpi"))) c.options.dpi = std::clamp(o.value(QStringLiteral("dpi")).toInt(), 72, 1200);
        if (o.contains(QStringLiteral("margin"))) c.options.margin = std::clamp(o.value(QStringLiteral("margin")).toDouble(), 0.0, 50.0);
        pdf = o.value(QStringLiteral("pdf"));
        out = pdf.isEmpty() && !o.contains(QStringLiteral("pdf")) ? PrintWindow::Output::Printer : PrintWindow::Output::Pdf;
        if (c.target != PrintWindow::Target::Viewport && pageNames.isEmpty()) {
            say(qtr("Print: the model has no page layouts."));
            return;
        }
    } else {
        class PrintWindow dlg(this, view->title(), !named.m_vp.IsPerspectiveProjection(), pageNames, currentPage, selBox);
        if (dlg.exec() != QDialog::Accepted) return;
        c = dlg.choice();
        out = dlg.output();
    }
    if (!named.m_vp.IsParallelProjection()) c.options.modelPerPaper = 0;

    // The sheets.
    const dn::ShadedPicture picture = shadedPictureMaker();
    std::vector<dn::PrintSheet> sheets;
    if (c.target == PrintWindow::Target::Viewport) {
        const dn::PaperSize* paper = dn::findPaperSize(c.paper.toStdString());
        const double pw = paper ? paper->width : 210, ph = paper ? paper->height : 297;
        const double w = c.landscape ? std::max(pw, ph) : std::min(pw, ph), h = c.landscape ? std::min(pw, ph) : std::max(pw, ph);
        dn::PrintSheet s = dn::viewportSheet(m_doc, named.m_vp, ViewportWidget::displayModeName(view->displayMode()).toStdString(), w, h,
                                             c.options, picture);
        s.name = view->title().toStdString();
        sheets.push_back(std::move(s));
    } else if (c.target == PrintWindow::Target::Page) {
        if (c.page < 0 || c.page >= int(m_doc.pages().size())) return;
        sheets.push_back(dn::pageSheet(m_doc, m_doc.pages()[size_t(c.page)], c.options, picture));
    } else {
        sheets = dn::allPageSheets(m_doc, c.options, picture);
    }
    if (sheets.empty()) return;
    const QString what = sheets.size() == 1 ? QString::fromStdString(sheets[0].name) : qtr("%1 pages").arg(sheets.size());

    if (out == PrintWindow::Output::Pdf) {
        if (pdf.isEmpty()) {
            const QString stem = m_path.isEmpty() ? windowTitle().remove(QStringLiteral("[*]")) : QFileInfo(m_path).completeBaseName();
            const QString dir = m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).path();
            pdf = QFileDialog::getSaveFileName(this, qtr("Save as PDF"), QDir(dir).filePath(stem + QStringLiteral(".pdf")),
                                               QStringLiteral("PDF (*.pdf)"));  // i18n: not shown
            if (pdf.isEmpty()) return;
        }
        if (!pdf.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) pdf += QStringLiteral(".pdf");
        std::string error;
        if (!dn::writePdf(sheets, pdf.toStdString(), &error)) {
            say(qtr("Could not write %1: %2").arg(pdf, QString::fromStdString(error)));
            return;
        }
        say(qtr("Printed %1 to %2 (vector PDF, %3 pages)").arg(what, QFileInfo(pdf).fileName()).arg(sheets.size()));
        return;
    }
    // The printer: the system's window picks it; each sheet on paper of its own size, drawn edge to edge.
    // A page size is given upright, with the way it is turned.
    auto setPaper = [](QPrinter& p, const dn::PrintSheet& s) {
        p.setPageSize(QPageSize(QSizeF(std::min(s.width, s.height), std::max(s.width, s.height)), QPageSize::Millimeter));
        p.setPageOrientation(s.width > s.height ? QPageLayout::Landscape : QPageLayout::Portrait);
    };
    QPrinter printer(QPrinter::HighResolution);
    printer.setFullPage(true);
    setPaper(printer, sheets[0]);
    printer.setDocName(what);
    QPrintDialog pd(&printer, this);
    if (pd.exec() != QDialog::Accepted) return;
    QPainter painter;
    for (size_t i = 0; i < sheets.size(); ++i) {
        setPaper(printer, sheets[i]);
        if (i == 0) {
            if (!painter.begin(&printer)) {
                say(qtr("Could not print: the printer did not start."));
                return;
            }
        } else {
            printer.newPage();
        }
        paintSheet(painter, sheets[i], printer.resolution() / 25.4);
    }
    painter.end();
    say(qtr("Sent %1 to the printer %2").arg(what, printer.printerName()));
}

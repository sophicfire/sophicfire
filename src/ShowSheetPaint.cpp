// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShowSheetPaint.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

#include "DiagramPaint.h"
#include "Language.h"

using namespace dn::render;

namespace {

const QColor kInk(0x17, 0x19, 0x1C), kSoft(0x6B, 0x70, 0x78), kLine(0xC9, 0xCD, 0xD2);

QRectF units(const SheetRect& r)
{
    return {r.x * kSheetUnitsPerMm, r.y * kSheetUnitsPerMm, r.w * kSheetUnitsPerMm, r.h * kSheetUnitsPerMm};
}

// The program's own font (Noto Sans SC, compiled beside it): the same on every system, Latin and Chinese, and it goes
// into the PDF as text.
QFont sheetFont(double points, double scale, QFont::Weight weight = QFont::Normal)
{
    loadDiagramFonts();
    QFont f(QStringLiteral("Noto Sans SC"));
    f.setPixelSize(std::max(1, int(std::lround(points * scale * 300 / 72))));
    f.setWeight(weight);
    // the bundled font is a variable one: a PDF has every weight in the first one used unless the axis is set too
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    f.setVariableAxis(QFont::Tag("wght"), float(int(weight)));
#endif
    return f;
}

// Text wrapped in `r`, whole lines only; false when some of it was left out (the last line ends with an ellipsis).
bool paintWrapped(QPainter& p, const QRectF& r, const QString& text, const QFont& font)
{
    const QFontMetricsF fm(font, p.device());
    const double step = std::ceil(fm.height() * 0.93);
    const int room = std::max(0, int(r.height() / step));
    p.setFont(font);
    int line = 0;
    const QStringList paragraphs = text.split(u'\n');
    for (int k = 0; k < paragraphs.size(); ++k) {
        const QString& s = paragraphs[k];
        QTextLayout l(s, font, p.device());
        QTextOption o;
        o.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        l.setTextOption(o);
        l.beginLayout();
        std::vector<std::pair<int, int>> runs;
        for (QTextLine tl = l.createLine(); tl.isValid(); tl = l.createLine()) {
            tl.setLineWidth(r.width());
            runs.emplace_back(tl.textStart(), tl.textLength());
        }
        l.endLayout();
        if (runs.empty()) runs.emplace_back(0, 0);
        for (size_t i = 0; i < runs.size(); ++i) {
            if (line >= room) return false;
            QString part = s.mid(runs[i].first, runs[i].second);
            const bool more = i + 1 < runs.size() || k + 1 < paragraphs.size();
            const bool cut = line + 1 == room && more;
            if (cut) part = fm.elidedText(part.trimmed() + QStringLiteral("\u2026"), Qt::ElideRight, r.width());
            p.drawText(QPointF(r.x(), r.y() + line * step + fm.ascent()), part);
            ++line;
            if (cut) return false;
        }
    }
    return true;
}

}  // namespace

QString showTimeText(double seconds)
{
    const double s = std::round(seconds * 10) / 10;
    if (s < 60) return qtr("%1 s").arg(s);
    const int minutes = int(s / 60);
    const double rest = std::round((s - minutes * 60) * 10) / 10;
    return rest == 0 ? qtr("%1 min").arg(minutes) : qtr("%1 min %2 s").arg(minutes).arg(rest);
}

QString showStopsText(int stops) { return stops == 1 ? qtr("1 stop") : qtr("%1 stops").arg(stops); }

QString showTransitionText(const std::string& t) { return t == "cut" ? qtr("Straight cut") : t == "fade" ? qtr("Fade") : qtr("Glide"); }

void paintShowSheetPage(QPainter& p, const Show& show, const SheetLayout& l, const SheetOptions& o, int page, const QString& date,
                        const std::function<QImage(int stop)>& picture, std::vector<int>* cut)
{
    const double k = l.textScale, mm = kSheetUnitsPerMm;
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.fillRect(QRectF(0, 0, l.width * mm, l.height * mm), Qt::white);
    auto oneLine = [&](const QRectF& r, Qt::Alignment a, const QString& text, const QFont& f, const QColor& c) {
        const QString shown = QFontMetricsF(f, p.device()).elidedText(text, Qt::ElideRight, r.width());
        p.setFont(f);
        p.setPen(c);
        p.drawText(r, int(a | Qt::AlignVCenter | Qt::TextSingleLine), shown);
        return shown == text;
    };
    const QFont small = sheetFont(8, k), head = sheetFont(13, k, QFont::DemiBold);
    // header and footer
    QRectF hr = units(l.header);
    const double dateWidth = o.showDate && !date.isEmpty() ? 45 * k * mm : 0;
    oneLine(hr.adjusted(0, 0, -dateWidth, 0), Qt::AlignLeft, QString::fromStdString(o.project).simplified(), head, kInk);
    if (dateWidth > 0) oneLine(QRectF(hr.right() - dateWidth, hr.y(), dateWidth, hr.height()), Qt::AlignRight, date, small, kSoft);
    p.setPen(QPen(kInk, 0.3 * mm));
    p.drawLine(QPointF(hr.left(), hr.bottom() + 1.5 * k * mm), QPointF(hr.right(), hr.bottom() + 1.5 * k * mm));
    const QRectF fr = units(l.footer);
    QString total = showStopsText(int(show.stops.size()));
    if (o.showTime) total += QStringLiteral(" · ") + showTimeText(showSeconds(show));
    oneLine(fr, Qt::AlignLeft, total, small, kSoft);
    oneLine(fr, Qt::AlignRight, QStringLiteral("%1 / %2").arg(page + 1).arg(std::max<size_t>(1, l.pages.size())), small, kSoft);
    if (page < 0 || page >= int(l.pages.size())) return;

    const QFont section = sheetFont(9.5, k, QFont::DemiBold), title = sheetFont(11, k, QFont::DemiBold), body = sheetFont(9.5, k);
    for (const SheetCell& c : l.pages[size_t(page)].cells) {
        const ShowStop& st = show.stops[size_t(c.stop)];
        if (c.heading.h > 0 && !c.section.empty())
            oneLine(units(c.heading).adjusted(0, 0, 0, -1.2 * k * mm), Qt::AlignLeft, QString::fromStdString(c.section).simplified(), section, kSoft);
        const QRectF pr = units(c.picture);
        const QImage img = picture ? picture(c.stop) : QImage();
        if (img.isNull()) p.fillRect(pr, QColor(0xF2, 0xF3, 0xF5));
        else p.drawImage(pr, img);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kLine, 0.2 * mm));
        p.drawRect(pr);
        // the number and the title, the caption, then the small line at the end of the text's place
        const QRectF tr = units(c.text);
        const double titleH = 6 * k * mm, smallH = (o.showTime || o.showTransition) ? 4.5 * k * mm : 0;
        const QString name = QString::fromStdString(st.title.empty() ? st.view : st.title).simplified();
        bool whole = oneLine(QRectF(tr.x(), tr.y(), tr.width(), titleH), Qt::AlignLeft, QStringLiteral("%1  %2").arg(c.stop + 1).arg(name), title, kInk);
        p.setPen(kInk);
        const QString caption = QString::fromStdString(st.caption).trimmed();
        if (!caption.isEmpty()) whole = paintWrapped(p, QRectF(tr.x(), tr.y() + titleH, tr.width(), tr.height() - titleH - smallH), caption, body) && whole;
        if (smallH > 0) {
            QStringList parts;
            if (o.showTime) parts << showTimeText(stopSeconds(show, c.stop));
            if (o.showTransition && c.stop > 0) parts << showTransitionText(st.transition);
            oneLine(QRectF(tr.x(), tr.bottom() - smallH, tr.width(), smallH), Qt::AlignLeft, parts.join(QStringLiteral(" · ")), small, kSoft);
        }
        if (!whole && cut) cut->push_back(c.stop);
    }
}

bool writeShowSheetPdf(const QString& path, const Show& show, const SheetOptions& o, const QString& date,
                       const std::function<QImage(int stop)>& picture, std::vector<int>* cut, QString* why)
{
    const SheetLayout l = showSheetLayout(show, o);
    if (l.pages.empty()) {
        if (why) *why = qtr("The presentation has no stops yet.");
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (why) *why = qtr("Cannot write %1.").arg(path) + u' ' + file.errorString();
        return false;
    }
    {
        QPdfWriter pdf(&file);
        pdf.setResolution(300);
        pdf.setPageSize(QPageSize(QSizeF(l.width, l.height), QPageSize::Millimeter, QString(), QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
        pdf.setTitle(QString::fromStdString(o.project));
        pdf.setCreator(QStringLiteral("Sophicfire"));
        QPainter p;
        if (!p.begin(&pdf)) {
            file.cancelWriting();
            if (why) *why = qtr("Cannot write %1.").arg(path);
            return false;
        }
        for (int i = 0; i < int(l.pages.size()); ++i) {
            if (i > 0) pdf.newPage();
            paintShowSheetPage(p, show, l, o, i, date, picture, cut);
        }
        p.end();
    }
    if (!file.commit()) {
        if (why) *why = qtr("Cannot write %1.").arg(path) + u' ' + file.errorString();
        return false;
    }
    return true;
}

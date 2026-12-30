// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SHOW-BOARD (docs/commands/presentation_board.md): the PresentationBoard command, its window's ties to the document
// and the render window, and the presentation written as storyboard sheets (PDF) for the window and for MCP.
#include <QDate>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QScreen>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "MainWindow.h"
#include "PresentationBoard.h"
#include "RenderWebView.h"
#include "RenderWindow.h"
#include "ShowSheetPaint.h"

bool MainWindow::runPresentationBoardCommand(const QString& text)
{
    if (text.trimmed().section(u' ', 0, 0).compare(QStringLiteral("PresentationBoard"), Qt::CaseInsensitive) != 0) return false;
    if (!RenderWebView::available()) {
        say(RenderWebView::unavailableText());
        return true;
    }
    if (headless()) {
        say(qtr("PresentationBoard: the Presentation Board is not opened in a program run without windows."));
        return true;
    }
    showPresentationBoard();
    say(qtr("PresentationBoard: the presentation's stops as a storyboard. Add View, drag to order, Export PDF are in its window."));
    return true;
}

RenderWindow* MainWindow::renderWindowUp()
{
    if (m_renderWindow && m_renderWindow->isVisible()) return m_renderWindow;
    RenderWindow* w = showRenderWindow();
    // the board asked for it: it stays in front
    if (m_presentationBoard) {
        m_presentationBoard->raise();
        m_presentationBoard->activateWindow();
    }
    return w;
}

void MainWindow::showPresentationBoard()
{
    if (!m_presentationBoard) {
        PresentationBoard::Hooks h;
        h.setShow = [this](const dn::render::Show& s, const QString& undo) {
            m_doc.changeDocumentText(dn::render::kShowKey, dn::render::showJson(s), undo.toStdString());
            setWindowModified(true);
            if (m_renderWindow) m_renderWindow->refreshShowPanel();
        };
        h.addView = [this](QString* why) -> QString {
            const QPointer<RenderWindow> w = renderWindowUp();
            if (!w->waitLoaded(60000) || !w) {
                *why = qtr("The render window's page is not up.");
                return {};
            }
            const QJsonObject cam = w->cameraNow(why);
            return cam.isEmpty() ? QString() : addNamedViewFromPage(cam);
        };
        h.play = [this](int from) {
            QString why;
            if (!renderWindowUp()->startShow(from, true, &why)) say(why);
        };
        h.preview = [this](int i) {
            QString why;
            RenderWindow* w = showRenderWindow();
            if (!w->gotoStop(i, &why)) say(why);
        };
        h.chosen = [this](int i) { if (m_renderWindow) m_renderWindow->selectStop(i); };
        h.pictures = [this](const dn::render::Show& show, const std::vector<int>& stops, QSize size,
                            const std::function<bool(int, const QImage&)>& each, QString* why) {
            return renderWindowUp()->stopPictures(show, stops, size.width(), size.height(), each, why);
        };
        h.project = [this] { return m_path.isEmpty() ? QString() : QFileInfo(m_path).completeBaseName(); };
        h.folder = [this] {
            return m_path.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : documentFolder();
        };
        h.exportSheets = [this](const QString& path, const dn::render::SheetOptions& o, const std::function<bool(int, int)>& progress,
                                QString* said, QString* why) {
            const bool ok = exportShowSheets(path, o, progress, nullptr, said, why);
            if (ok) say(*said);
            return ok;
        };
        m_presentationBoard = new PresentationBoard(m_doc, h, this);
        const QRect free = screen()->availableGeometry();
        m_presentationBoard->resize(std::min(m_presentationBoard->width(), free.width() - 40), std::min(m_presentationBoard->height(), free.height() - 60));
    }
    m_presentationBoard->show();
    m_presentationBoard->raise();
    m_presentationBoard->activateWindow();
}

bool MainWindow::exportShowSheets(const QString& path, const dn::render::SheetOptions& o, const std::function<bool(int done, int total)>& progress,
                                  QJsonObject* info, QString* said, QString* why)
{
    const dn::render::Show show = dn::render::documentShow(m_doc);
    const int n = int(show.stops.size());
    if (n == 0) {
        *why = qtr("The presentation has no stops yet.");
        return false;
    }
    // each picture at the size it has on the paper, 200 to the inch
    const dn::render::SheetLayout l = dn::render::showSheetLayout(show, o);
    const double mm = l.pages[0].cells[0].picture.w;
    const int w = int(std::lround(mm / 25.4 * 200)), hgt = int(std::lround(w * 9.0 / 16));
    std::vector<int> all;
    for (int i = 0; i < n; ++i) all.push_back(i);
    QHash<int, QImage> pictures;
    const bool drawn = renderWindowUp()->stopPictures(show, all, w, hgt, [&](int i, const QImage& img) {
        pictures.insert(i, img.convertToFormat(QImage::Format_RGB32));
        return !progress || progress(int(pictures.size()), n);
    }, why);
    if (!drawn) return false;
    std::vector<int> cut;
    const QString date = QLocale(dn::currentLanguage()).toString(QDate::currentDate(), QLocale::ShortFormat);
    if (!writeShowSheetPdf(path, show, o, date, [&](int i) { return pictures.value(i); }, &cut, why)) return false;
    QStringList short_;
    QJsonArray cutJson;
    for (int i : cut) {
        short_ << QString::number(i + 1);
        cutJson.append(i + 1);
    }
    const int pages = int(l.pages.size());
    *said = qtr("%1 stops on %2 pages written to %3.").arg(n).arg(pages).arg(QDir::toNativeSeparators(path));
    if (!cut.empty()) *said += u' ' + qtr("The text of stop %1 did not fit and ends with \u2026: shorten it, or put fewer stops on a page.").arg(short_.join(QStringLiteral(", ")));
    if (info)
        *info = QJsonObject{{"path", path}, {"stops", n}, {"pages", pages}, {"text_cut_at_stops", cutJson}, {"seconds", dn::render::showSeconds(show)}};
    return true;
}

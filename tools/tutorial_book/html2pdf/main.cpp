// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58B (docs/commands/batch58_plan.md): one HTML page printed to a PDF with Qt WebEngine (the Chromium inside Qt,
// already on the machine with Qt), so the tutorial's PDF is typeset by the same style sheet as its web page.
//
//   sophicfire_html2pdf IN.html OUT.pdf [TOP RIGHT BOTTOM LEFT]   (margins in millimetres, default 22 22 24 22)
//
// A4, portrait. The page's own @page rules give the running head and the page numbers (in the margins given here).
// It waits for the page to load and for its fonts to be ready before printing. Exit code 0 when the PDF is written.
#include <QApplication>
#include <QFileInfo>
#include <QPageLayout>
#include <QPageSize>
#include <QTimer>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QWebEngineSettings>
#include <cstdio>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s IN.html OUT.pdf [TOP RIGHT BOTTOM LEFT]\n", argv[0]);
        return 1;
    }
    const QString in = QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath();
    const QString out = QFileInfo(QString::fromLocal8Bit(argv[2])).absoluteFilePath();
    double m[4] = {22, 22, 24, 22};
    for (int i = 0; i < 4 && 3 + i < argc; ++i) m[i] = QString::fromLocal8Bit(argv[3 + i]).toDouble();
    const QPageLayout layout(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(m[3], m[0], m[1], m[2]), QPageLayout::Millimeter);

    // A view of the text block's width (A4 less the margins, at 96 px an inch), never shown on screen: without one the
    // page is laid out in a window of no size, and width media queries and measurements go wrong.
    QWebEngineView view;
    view.setAttribute(Qt::WA_DontShowOnScreen);
    view.resize(int((210.0 - m[1] - m[3]) / 25.4 * 96.0), 1100);
    view.show();
    QWebEnginePage& page = *view.page();
    page.settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    page.settings()->setAttribute(QWebEngineSettings::PrintElementBackgrounds, true);
    QObject::connect(&page, &QWebEnginePage::loadFinished, [&](bool ok) {
        if (!ok) {
            std::fprintf(stderr, "could not load %s\n", qPrintable(in));
            app.exit(2);
            return;
        }
        // Fonts and pictures settled first; a short pause after for the layout.
        page.runJavaScript(QStringLiteral("document.fonts.ready.then(()=>1)"), [&](const QVariant&) {
            QTimer::singleShot(800, [&] { page.printToPdf(out, layout); });
        });
    });
    QObject::connect(&page, &QWebEnginePage::pdfPrintingFinished, [&](const QString&, bool ok) {
        if (!ok) std::fprintf(stderr, "could not write %s\n", qPrintable(out));
        app.exit(ok ? 0 : 3);
    });
    QTimer::singleShot(120000, [&] {
        std::fprintf(stderr, "gave up after 120 s\n");
        app.exit(4);
    });
    page.load(QUrl::fromLocalFile(in));
    return app.exec();
}

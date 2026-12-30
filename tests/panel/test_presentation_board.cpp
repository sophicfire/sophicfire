// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SHOW-BOARD (docs/commands/presentation_board.md): the Presentation Board on a real document with stand-in
// pictures. Stops from the document, texts written in place, dragged into order and between sections with real mouse
// events, sections named, folded and moved, pictures asked for only when missing or on Update, and the PDF: its pages,
// its text kept, a failure that leaves the old file. DNURBS_PANEL_PICTURES=<folder>: pictures and PDFs kept there.
#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QToolButton>
#include <cstdio>

#include "PresentationBoard.h"
#include "ShowSheetPaint.h"
#include "core/Document.h"
#include "core/NamedViews.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_presentation_board.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void mouse(QWidget* w, QEvent::Type t, const QPoint& global)
{
    QMouseEvent e(t, QPointF(w->mapFromGlobal(global)), QPointF(global), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                  t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}
void drag(QWidget* from, const QPoint& to)
{
    const QPoint a = from->mapToGlobal(from->rect().center());
    mouse(from, QEvent::MouseButtonPress, a);
    mouse(from, QEvent::MouseMove, (a + to) / 2);
    mouse(from, QEvent::MouseMove, to);
    mouse(from, QEvent::MouseButtonRelease, to);
    QApplication::processEvents();
}
QImage standIn(int i, QSize s)
{
    QImage img(s, QImage::Format_RGB32);
    img.fill(QColor::fromHsv((i * 50) % 360, 60, 225));
    QPainter p(&img);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x55, 0x5a, 0x62));
    p.drawRect(QRectF(s.width() * (0.2 + 0.05 * (i % 6)), s.height() * 0.3, s.width() * 0.3, s.height() * 0.45));
    return img;
}
int pdfPages(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return -1;
    const QString s = QString::fromLatin1(f.readAll());
    return int(s.count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b"))));
}
}  // namespace

void presentationBoardChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    using namespace dn::render;
    dn::Document doc;
    for (const char* n : {"River", "Street", "Hall", "Roof"}) {
        dn::NamedView v;
        v.name = n;
        doc.setNamedViews(dn::withNamedView(doc.namedViews(), v));
    }
    std::vector<int> asked;
    int previewed = -1, chosen = -1;
    PresentationBoard::Hooks h;
    h.setShow = [&](const Show& s, const QString& undo) { doc.changeDocumentText(kShowKey, showJson(s), undo.toStdString()); };
    h.addView = [](QString*) { return QStringLiteral("Roof"); };
    h.preview = [&](int i) { previewed = i; };
    h.chosen = [&](int i) { chosen = i; };
    h.pictures = [&](const Show&, const std::vector<int>& stops, QSize size, const std::function<bool(int, const QImage&)>& each, QString*) {
        for (int i : stops) {
            asked.push_back(i);
            if (!each(i, standIn(i, size))) return false;
        }
        return true;
    };
    const QString keep = qEnvironmentVariable("DNURBS_PANEL_PICTURES");
    auto grab = [&](QWidget& w, const char* name) { if (!keep.isEmpty()) w.grab().save(QDir(keep).filePath(QString::fromLatin1(name))); };
    auto views = [&] {
        std::string t;
        for (const ShowStop& s : documentShow(doc).stops) t += s.view + (s.section.empty() ? "" : ":" + s.section) + " ";
        return t;
    };

    auto* board = new PresentationBoard(doc, h);
    PresentationBoard& b = *board;
    b.resize(900, 760);
    b.show();
    QApplication::processEvents();
    auto part = [&](const QString& name) -> QWidget* {
        // a card taken away is still there, hidden, until the event loop comes round
        for (QWidget* w : b.findChildren<QWidget*>(name))
            if (w->isVisibleTo(&b)) return w;
        return nullptr;
    };
    auto* empty = b.findChild<QLabel*>(QStringLiteral("boardEmptyText"));
    CHECK(empty && empty->isVisibleTo(&b));
    CHECK(!b.findChild<QPushButton*>(QStringLiteral("boardExport"))->isEnabled());
    grab(b, "board_empty.png");

    // the first stop from the window; its picture comes by itself
    b.findChild<QPushButton*>(QStringLiteral("boardAdd"))->click();
    CHECK(views() == "Roof " && b.hasPicture(0) && !b.pictureStale(0) && asked == std::vector<int>{0});
    CHECK(!empty->isVisibleTo(&b));

    // four stops written as MCP would
    Show s;
    for (const char* n : {"River", "Street", "Hall", "Roof"}) {
        ShowStop st;
        st.view = n;
        s.stops.push_back(st);
    }
    s.stops[0].title = "从江对岸看";
    s.stops[0].caption = "体量沿河退台，最高处在西侧。";
    doc.changeDocumentText(kShowKey, showJson(s), "Presentation");
    b.refresh();
    asked.clear();
    b.updatePictures(false);
    CHECK(asked == (std::vector<int>{0, 1, 2}));  // Roof has one already

    // the texts and the time, written in place, one undo step each
    auto* title = qobject_cast<QLineEdit*>(part(QStringLiteral("boardTitle2")));
    CHECK(title && title->placeholderText() == u"Street");
    if (title) {
        title->setText(QStringLiteral("Corner"));
        emit title->editingFinished();
    }
    CHECK(documentShow(doc).stops[1].title == "Corner");
    if (auto* hold = qobject_cast<QDoubleSpinBox*>(part(QStringLiteral("boardHold2")))) {
        hold->setValue(7);
        emit hold->editingFinished();
    }
    CHECK(documentShow(doc).stops[1].hold == 7);
    CHECK(!b.pictureStale(1));  // its picture is not touched by them
    CHECK(doc.undo() && documentShow(doc).stops[1].hold == 4 && documentShow(doc).stops[1].title == "Corner");
    b.refresh();
    if (auto* hold = qobject_cast<QDoubleSpinBox*>(part(QStringLiteral("boardHold2")))) CHECK(hold->value() == 4);
    // a caption being typed stays when something else changes, and is kept
    auto* caption = qobject_cast<QPlainTextEdit*>(part(QStringLiteral("boardCaption3")));
    CHECK(caption != nullptr);
    if (caption) {
        caption->setPlainText(QStringLiteral("Light from above"));
        Show other = documentShow(doc);
        other.stops[0].title = "River view";
        doc.changeDocumentText(kShowKey, showJson(other), "from outside");
        b.refresh();
        CHECK(caption->toPlainText() == u"Light from above");
        CHECK(qobject_cast<QLineEdit*>(part(QStringLiteral("boardTitle1")))->text() == u"River view");
        if (auto* t1 = qobject_cast<QLineEdit*>(part(QStringLiteral("boardTitle1")))) emit t1->editingFinished();
        CHECK(documentShow(doc).stops[2].caption == "Light from above");
    }

    // the model changed: marked, drawn again only when asked
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    b.refresh();
    asked.clear();
    b.updatePictures(false);
    CHECK(asked.empty() && b.pictureStale(0) && b.hasPicture(0));
    grab(b, "board_out_of_date.png");
    b.findChild<QPushButton*>(QStringLiteral("boardUpdate"))->click();
    CHECK(asked.size() == 4 && !b.pictureStale(0) && !b.pictureStale(3));

    // dragged: the first to after the third
    if (QWidget* third = part(QStringLiteral("boardCard3"))) {
        drag(part(QStringLiteral("boardPicture1")), third->mapToGlobal(QPoint(third->width() - 20, 60)));
        CHECK(views() == "Street Hall River Roof " && b.current() == 2 && chosen == 2);
    }
    CHECK(doc.undo() && views() == "River Street Hall Roof ");
    b.refresh();
    CHECK(!b.pictureStale(0) && !b.pictureStale(3));  // an undo of the order leaves the pictures as they are
    // the picture has its whole place on the card
    QWidget *pic1 = part(QStringLiteral("boardPicture1")), *title1 = part(QStringLiteral("boardTitle1"));
    CHECK(pic1 && title1 && title1->mapTo(&b, QPoint()).y() >= pic1->mapTo(&b, QPoint(0, pic1->height())).y());

    // sections: a stop dragged from one to the other, a section moved, named, folded
    s = documentShow(doc);
    s.stops[0].section = s.stops[1].section = "Arrive";
    s.stops[2].section = s.stops[3].section = "Inside";
    doc.changeDocumentText(kShowKey, showJson(s), "sections");
    b.refresh();
    QApplication::processEvents();
    grab(b, "board_sections.png");
    if (QWidget* third = part(QStringLiteral("boardCard3"))) {
        drag(part(QStringLiteral("boardPicture2")), third->mapToGlobal(QPoint(10, 60)));
        CHECK(views() == "River:Arrive Street:Inside Hall:Inside Roof:Inside ");
    }
    if (QWidget* first = part(QStringLiteral("boardCard1"))) {
        drag(part(QStringLiteral("boardSectionGrip2")), first->mapToGlobal(QPoint(40, -60)));
        CHECK(views() == "Street:Inside Hall:Inside Roof:Inside River:Arrive ");
    }
    if (auto* name = qobject_cast<QLineEdit*>(part(QStringLiteral("boardSection1")))) {
        name->setText(QStringLiteral("室内"));
        emit name->editingFinished();
        QApplication::processEvents();
        CHECK(views() == "Street:室内 Hall:室内 Roof:室内 River:Arrive ");
    }
    if (auto* fold = qobject_cast<QToolButton*>(part(QStringLiteral("boardFold1")))) {
        fold->click();
        QApplication::processEvents();
        CHECK(!part(QStringLiteral("boardCard1")) && part(QStringLiteral("boardCard4")));
    }

    // a view that is gone is said, and not asked for
    doc.setNamedViews({doc.namedViews()[1], doc.namedViews()[2], doc.namedViews()[3]});
    b.refresh();
    asked.clear();
    b.updatePictures(true);
    CHECK(std::find(asked.begin(), asked.end(), 3) == asked.end());
    CHECK(previewed == -1);
    b.close();
    QApplication::processEvents();

    // ---------------------------------------------------------------- the PDF
    QTemporaryDir tmp;
    const QDir out(keep.isEmpty() ? tmp.path() : keep);
    s = {};
    for (int i = 0; i < 10; ++i) {
        ShowStop st;
        st.view = "v";
        st.title = i % 2 ? "Stop from the street" : "从江对岸看过去的第一眼";
        st.caption = i == 4 ? QStringLiteral("这一段说明特别长，用来看放不下的时候怎么办。").repeated(90).toStdString()
                            : i % 2 ? "The volume steps back along the river; the highest part stands on the west side." : "体量沿河退台，最高处在西侧。\n入口在转角。";
        st.section = i < 4 ? "到达" : "Inside";
        if (i == 5) st.transition = "cut";
        s.stops.push_back(st);
    }
    for (const char* paper : {"a4", "a3", "16x9"})
        for (int per : {3, 6, 9}) {
            SheetOptions o;
            o.paper = paper;
            o.perPage = per;
            o.project = "河岸文化中心 Riverside";
            o.showTransition = true;
            const QString path = out.filePath(QStringLiteral("sheets_%1_%2.pdf").arg(QString::fromLatin1(paper)).arg(per));
            std::vector<int> cut;
            QString why;
            CHECK(writeShowSheetPdf(path, s, o, QStringLiteral("2026-12-29"), [](int i) { return standIn(i, QSize(800, 450)); }, &cut, &why));
            CHECK(pdfPages(path) == (10 + per - 1) / per);
            CHECK(cut == std::vector<int>{4});  // the long one said, none of the others
        }
    // a place that cannot be written: false, a reason, and an older file as it was
    QString why;
    CHECK(!writeShowSheetPdf(tmp.filePath(QStringLiteral("none/x.pdf")), s, {}, {}, nullptr, nullptr, &why) && !why.isEmpty());
    CHECK(!writeShowSheetPdf(tmp.filePath(QStringLiteral("x.pdf")), {}, {}, {}, nullptr, nullptr, &why) && !QFile::exists(tmp.filePath(QStringLiteral("x.pdf"))));
    CHECK(showTimeText(4) == u"4 s" && showTimeText(65.5) == u"1 min 5.5 s" && showTimeText(60) == u"1 min");
    std::printf("  presentation board: PDFs in %s\n", out.path().toUtf8().constData());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SHOW-BOARD (docs/commands/presentation_board.md). See PresentationBoard.h.
#include "PresentationBoard.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "Language.h"
#include "ShowSheetPaint.h"
#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/NamedViews.h"

using namespace dn::render;

namespace {

constexpr int kCardW = 256, kPicW = 240, kPicH = 135, kCardH = 300, kGap = 14, kEdge = 16, kHeaderH = 34;
const QColor kSoft(0x6B, 0x70, 0x78), kRed(0xE8, 0x47, 0x2B);

// A place the mouse drags by: a card's picture, a header's grip.
class DragArea : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void(QPainter&)> draw;
    std::function<void(const QPoint&)> press, move, release, menu;
    std::function<void()> twice;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        if (draw) draw(p);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && press) press(e->globalPosition().toPoint());
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if ((e->buttons() & Qt::LeftButton) && move) move(e->globalPosition().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && release) release(e->globalPosition().toPoint());
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && twice) twice();
    }
    void contextMenuEvent(QContextMenuEvent* e) override
    {
        if (menu) menu(e->globalPos());
    }
};

QString q(const std::string& s) { return QString::fromStdString(s); }

// The page shown in the export window, at the size it has there.
class SheetPreview : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void(QPainter&, QRectF)> draw;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        if (draw) draw(p, rect());
    }
};

}  // namespace

struct PresentationBoard::Card {
    QFrame* box = nullptr;
    DragArea* picture = nullptr;
    QLabel* number = nullptr;
    QLineEdit* title = nullptr;
    QPlainTextEdit* caption = nullptr;
    QLabel* way = nullptr;
    QDoubleSpinBox* hold = nullptr;
};

struct PresentationBoard::Header {
    QWidget* box = nullptr;
    QToolButton* fold = nullptr;
    DragArea* grip = nullptr;
    QLineEdit* name = nullptr;
    QLabel* sum = nullptr;
};

PresentationBoard::PresentationBoard(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent, Qt::Window), m_doc(doc), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("presentationBoard"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(qtr("Presentation Board"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* bar = new QWidget(this);
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(kEdge, 8, kEdge, 8);
    m_summary = new QLabel(bar);
    m_summary->setObjectName(QStringLiteral("boardSummary"));
    h->addWidget(m_summary);
    h->addStretch(1);
    auto button = [&](const char* name, const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, bar);
        b->setObjectName(QString::fromLatin1(name));
        b->setToolTip(tip);
        b->setAutoDefault(false);
        h->addWidget(b);
        return b;
    };
    m_add = button("boardAdd", qtr("Add View"), qtr("A stop at the render window's camera now, after the chosen one (kept as a named view)"));
    m_named = button("boardNamed", qtr("Named Views..."), qtr("Stops from named views the model already has"));
    m_update = button("boardUpdate", qtr("Update Pictures"), qtr("Draw again the pictures that are out of date"));
    m_play = button("boardPlay", qtr("Play"), qtr("Full screen from the first stop: → Space or a click: next, ←: back, Esc: end"));
    m_export = button("boardExport", qtr("Export PDF..."), qtr("The storyboard as sheets to send or print: pictures with their texts and times"));
    v->addWidget(bar);
    auto* line = new QWidget(this);
    auto* lh = new QHBoxLayout(line);
    lh->setContentsMargins(kEdge, 0, kEdge, 6);
    m_message = new QLabel(line);
    m_message->setObjectName(QStringLiteral("boardMessage"));
    m_message->setWordWrap(true);
    lh->addWidget(m_message, 1);
    m_message->hide();
    m_progress = new QProgressBar(line);
    m_progress->setObjectName(QStringLiteral("boardProgress"));
    m_progress->setFixedWidth(180);
    lh->addWidget(m_progress);
    m_cancel = new QPushButton(qtr("Cancel"), line);
    m_cancel->setObjectName(QStringLiteral("boardCancel"));
    m_cancel->setAutoDefault(false);
    lh->addWidget(m_cancel);
    m_progress->hide();
    m_cancel->hide();
    v->addWidget(line);
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(false);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_canvas = new QWidget;
    m_canvas->setObjectName(QStringLiteral("boardCanvas"));
    m_scroll->setWidget(m_canvas);
    m_scroll->viewport()->installEventFilter(this);
    v->addWidget(m_scroll, 1);

    // nothing yet: what to do, and to start right there
    m_empty = new QWidget(m_canvas);
    auto* ev = new QVBoxLayout(m_empty);
    auto* say = new QLabel(qtr("Turn the view in the render window to what you want to show first, then press Add View: that is the first stop."), m_empty);
    say->setObjectName(QStringLiteral("boardEmptyText"));
    say->setWordWrap(true);
    say->setAlignment(Qt::AlignCenter);
    ev->addStretch(1);
    ev->addWidget(say);
    auto* er = new QHBoxLayout;
    er->addStretch(1);
    auto* e1 = new QPushButton(qtr("Add View"), m_empty);
    auto* e2 = new QPushButton(qtr("From Named Views..."), m_empty);
    e1->setObjectName(QStringLiteral("boardEmptyAdd"));
    e2->setObjectName(QStringLiteral("boardEmptyNamed"));
    connect(e1, &QPushButton::clicked, m_add, &QPushButton::click);
    connect(e2, &QPushButton::clicked, m_named, &QPushButton::click);
    er->addWidget(e1);
    er->addWidget(e2);
    er->addStretch(1);
    ev->addLayout(er);
    ev->addStretch(2);
    m_empty->hide();
    m_mark = new QWidget(m_canvas);
    m_mark->setObjectName(QStringLiteral("boardDropMark"));
    m_mark->setAttribute(Qt::WA_StyledBackground, true);
    m_mark->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_mark->setStyleSheet(QStringLiteral("background: %1; border-radius: 2px;").arg(kRed.name()));
    m_mark->hide();

    connect(m_add, &QPushButton::clicked, this, [this] {
        if (m_busy || !m_hooks.addView) return;
        commitTexts();
        QString why;
        const QPointer<PresentationBoard> self(this);
        const QString name = m_hooks.addView(&why);
        if (!self) return;
        if (name.isEmpty()) return message(why.isEmpty() ? qtr("The render window's camera could not be kept as a named view.") : why, true);
        addStops({name.toStdString()}, qtr("Presentation: add a stop"));
        updatePictures(false);
    });
    connect(m_named, &QPushButton::clicked, this, [this] { addNamedViews(); });
    connect(m_update, &QPushButton::clicked, this, [this] {
        commitTexts();
        m_tried.clear();
        updatePictures(true);
    });
    connect(m_play, &QPushButton::clicked, this, [this] {
        commitTexts();
        if (!m_busy && m_hooks.play && !m_show.stops.empty()) m_hooks.play(0);
    });
    connect(m_export, &QPushButton::clicked, this, [this] { exportDialog(); });
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_cancelled = true; });

    m_captions = new QTimer(this);
    m_captions->setSingleShot(true);
    m_captions->setInterval(700);
    connect(m_captions, &QTimer::timeout, this, [this] { commitTexts(); });
    m_poll = new QTimer(this);
    m_poll->setInterval(400);
    connect(m_poll, &QTimer::timeout, this, [this] {
        if (!m_busy && !m_dragging) refresh();
    });
    resize(1120, 760);
    refresh();
}

void PresentationBoard::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    m_poll->start();
    place();
    if (m_firstAsked) return;
    m_firstAsked = true;
    QTimer::singleShot(0, this, [this] { updatePictures(false); });
}

void PresentationBoard::closeEvent(QCloseEvent* e)
{
    commitTexts();
    m_cancelled = true;
    QWidget::closeEvent(e);
}

void PresentationBoard::keyPressEvent(QKeyEvent* e)
{
    // on the board itself (not in a field: those take their keys)
    if (!m_busy && m_current >= 0 && (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)) return removeStop(m_current);
    if (e->key() == Qt::Key_Escape && m_dragging) {
        m_dragging = false;
        m_pressStop = m_pressSection = -1;
        m_mark->hide();
        return;
    }
    const int step = e->key() == Qt::Key_Right ? 1 : e->key() == Qt::Key_Left ? -1 : 0;
    if (step && !m_show.stops.empty()) return choose(std::clamp(m_current + step, 0, int(m_show.stops.size()) - 1));
    QWidget::keyPressEvent(e);
}

bool PresentationBoard::eventFilter(QObject* o, QEvent* e)
{
    if (m_scroll && o == m_scroll->viewport() && e->type() == QEvent::Resize) place();
    // the wheel over a time that is not being edited scrolls the board
    if (e->type() == QEvent::Wheel && qobject_cast<QDoubleSpinBox*>(o) && !static_cast<QWidget*>(o)->hasFocus()) {
        e->ignore();
        return true;
    }
    if (e->type() == QEvent::FocusIn)
        for (size_t i = 0; i < m_cards.size(); ++i)
            if (o == m_cards[i]->title || o == m_cards[i]->caption || o == m_cards[i]->hold) choose(int(i));
    return QWidget::eventFilter(o, e);
}

// ---------------------------------------------------------------- the document
void PresentationBoard::change(const std::function<bool(Show&)>& f, const QString& undoName)
{
    Show s = documentShow(m_doc);
    if (!f(s)) return;
    if (m_hooks.setShow) m_hooks.setShow(s, undoName);
    refresh();
}

void PresentationBoard::refresh()
{
    const std::string text = dn::documentTextValue(m_doc, kShowKey);
    const QString model = q(modelStamp(m_doc));
    const Show s = documentShow(m_doc);
    std::vector<std::string> keys;
    for (int i = 0; i < int(s.stops.size()); ++i) keys.push_back(stopPictureKey(m_doc, s, i, model.toStdString()));
    const bool first = m_cards.empty() && m_headers.empty();
    if (!first && text == m_text && keys == m_keys) return;
    auto shape = [](const Show& show) {
        std::vector<std::pair<std::string, int>> v;
        for (const ShowSection& x : showSections(show)) v.emplace_back(x.name, x.count);
        return v;
    };
    const bool same = !first && shape(s) == shape(m_show);
    const Show before = m_show;
    m_show = s;
    m_text = text;
    m_model = model;
    m_keys = std::move(keys);
    // pictures no stop uses now are let go
    QSet<QString> used;
    for (const std::string& k : m_keys) used.insert(q(k));
    for (const ShowStop& st : m_show.stops) used.insert(m_lastOf.value(q(st.view)));
    for (auto it = m_pictures.begin(); it != m_pictures.end();) it = used.contains(it.key()) ? std::next(it) : m_pictures.erase(it);
    m_current = m_show.stops.empty() ? -1 : std::clamp(m_current, 0, int(m_show.stops.size()) - 1);
    if (!same) rebuild();
    else {
        // a field is written only when its own value changed in the document, so one being typed in keeps its text
        m_filling = true;
        for (size_t i = 0; i < m_cards.size(); ++i) {
            const ShowStop &a = before.stops[i], &b = m_show.stops[i];
            if (a.title != b.title && m_cards[i]->title->text() != q(b.title)) m_cards[i]->title->setText(q(b.title));
            if (a.caption != b.caption && m_cards[i]->caption->toPlainText() != q(b.caption)) m_cards[i]->caption->setPlainText(q(b.caption));
            if (a.hold != b.hold && m_cards[i]->hold->value() != b.hold) m_cards[i]->hold->setValue(b.hold);
        }
        m_filling = false;
    }
    fill();
}

// The texts typed and not yet kept.
void PresentationBoard::commitTexts()
{
    m_captions->stop();
    if (m_filling) return;
    Show s = documentShow(m_doc);
    if (s.stops.size() != m_cards.size() || !(s == m_show)) return;
    bool changed = false;
    for (size_t i = 0; i < m_cards.size(); ++i) {
        const std::string t = m_cards[i]->title->text().toStdString(), c = m_cards[i]->caption->toPlainText().toStdString();
        if (s.stops[i].title != t) { s.stops[i].title = t; changed = true; }
        if (s.stops[i].caption != c) { s.stops[i].caption = c; changed = true; }
    }
    if (!changed) return;
    if (m_hooks.setShow) m_hooks.setShow(s, qtr("Presentation: edit a stop"));
    refresh();
}

// ---------------------------------------------------------------- the cards
void PresentationBoard::rebuild()
{
    // not deleted on the spot: this may come from one of their own signals
    for (Card* c : m_cards) {
        c->box->hide();
        c->box->disconnect();
        for (QObject* w : {static_cast<QObject*>(c->title), static_cast<QObject*>(c->caption), static_cast<QObject*>(c->hold)}) {
            w->removeEventFilter(this);
            w->disconnect(this);
        }
        c->box->deleteLater();
        delete c;
    }
    for (Header* x : m_headers) {
        x->box->hide();
        x->name->disconnect(this);
        x->fold->disconnect(this);
        x->box->deleteLater();
        delete x;
    }
    m_cards.clear();
    m_headers.clear();
    m_filling = true;
    if (hasSections(m_show)) {
        const auto list = showSections(m_show);
        for (int i = 0; i < int(list.size()); ++i) {
            auto* x = new Header;
            x->box = new QWidget(m_canvas);
            auto* h = new QHBoxLayout(x->box);
            h->setContentsMargins(0, 4, 0, 4);
            h->setSpacing(6);
            x->grip = new DragArea(x->box);
            x->grip->setObjectName(QStringLiteral("boardSectionGrip%1").arg(i + 1));
            x->grip->setFixedSize(16, 22);
            x->grip->setCursor(Qt::OpenHandCursor);
            x->grip->setToolTip(qtr("Drag to move the whole section"));
            x->grip->draw = [](QPainter& p) {
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(Qt::NoPen);
                p.setBrush(kSoft);
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 2; ++c) p.drawEllipse(QPointF(5 + c * 6, 5 + r * 6), 1.4, 1.4);
            };
            x->grip->press = [this, i](const QPoint& at) { dragPress(-1, i, at); };
            x->grip->move = [this](const QPoint& at) { dragMove(at); };
            x->grip->release = [this](const QPoint& at) { dragRelease(at); };
            h->addWidget(x->grip);
            const QString name = q(list[size_t(i)].name);
            x->fold = new QToolButton(x->box);
            x->fold->setObjectName(QStringLiteral("boardFold%1").arg(i + 1));
            x->fold->setAutoRaise(true);
            x->fold->setFixedSize(20, 20);
            x->fold->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; }"));
            x->fold->setArrowType(m_folded.contains(name) ? Qt::RightArrow : Qt::DownArrow);
            x->fold->setToolTip(qtr("Show or hide this section's stops"));
            connect(x->fold, &QToolButton::clicked, this, [this, name] {
                if (!m_folded.remove(name)) m_folded.insert(name);
                QTimer::singleShot(0, this, [this] { rebuild(); fill(); });
            });
            h->addWidget(x->fold);
            x->name = new QLineEdit(name, x->box);
            x->name->setObjectName(QStringLiteral("boardSection%1").arg(i + 1));
            x->name->setPlaceholderText(qtr("Section name"));
            x->name->setFixedWidth(240);
            QFont f = x->name->font();
            f.setBold(true);
            x->name->setFont(f);
            QLineEdit* edit = x->name;
            connect(edit, &QLineEdit::editingFinished, this, [this, i, edit, name] {
                const std::string to = edit->text().trimmed().toStdString();
                if (m_folded.remove(name)) m_folded.insert(q(to));
                change([&](Show& s) { return renameSection(s, i, to); }, qtr("Presentation: name a section"));
            });
            h->addWidget(x->name);
            x->sum = new QLabel(x->box);
            x->sum->setObjectName(QStringLiteral("boardSectionSum%1").arg(i + 1));
            h->addWidget(x->sum);
            h->addStretch(1);
            m_headers.push_back(x);
        }
    }
    for (int i = 0; i < int(m_show.stops.size()); ++i) {
        const ShowStop& st = m_show.stops[size_t(i)];
        auto* c = new Card;
        c->box = new QFrame(m_canvas);
        c->box->setObjectName(QStringLiteral("boardCard%1").arg(i + 1));
        c->box->setAttribute(Qt::WA_StyledBackground, true);
        c->box->setFixedSize(kCardW, kCardH);
        auto* v = new QVBoxLayout(c->box);
        v->setContentsMargins(8, 8, 8, 6);
        v->setSpacing(4);
        c->picture = new DragArea(c->box);
        c->picture->setObjectName(QStringLiteral("boardPicture%1").arg(i + 1));
        c->picture->setFixedSize(kPicW, kPicH);
        c->picture->setToolTip(qtr("Drag to put it elsewhere, double-click to look at it in the render window, right-click for more"));
        c->picture->draw = [this, i](QPainter& p) {
            p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
            const QRect r(0, 0, kPicW, kPicH);
            p.fillRect(r, QColor(0xEE, 0xF0, 0xF2));
            const bool there = i < int(m_show.stops.size()) && dn::namedViewIndex(m_doc.namedViews(), m_show.stops[size_t(i)].view) >= 0;
            const QPixmap pm = there ? pictureOf(i) : QPixmap();
            p.setPen(kSoft);
            if (!pm.isNull()) p.drawPixmap(r, pm);
            else if (i < int(m_show.stops.size()))
                p.drawText(r.adjusted(10, 10, -10, -10), int(Qt::AlignCenter) | int(Qt::TextWordWrap),
                           there ? (m_busy ? qtr("Drawing...") : qtr("No picture yet: press Update Pictures")) : qtr("There is no named view %1").arg(q(m_show.stops[size_t(i)].view)));
            if (!pm.isNull() && pictureStale(i)) {
                const QString t = qtr("Out of date");
                const QRect b(6, 6, p.fontMetrics().horizontalAdvance(t) + 14, p.fontMetrics().height() + 4);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 255, 255, 235));
                p.drawRoundedRect(b, 4, 4);
                p.setPen(kRed);
                p.drawText(b, Qt::AlignCenter, t);
            }
        };
        c->picture->press = [this, i](const QPoint& at) {
            choose(i);
            setFocus();
            dragPress(i, -1, at);
        };
        c->picture->move = [this](const QPoint& at) { dragMove(at); };
        c->picture->release = [this](const QPoint& at) { dragRelease(at); };
        c->picture->twice = [this, i] {
            commitTexts();
            if (!m_busy && m_hooks.preview) m_hooks.preview(i);
        };
        c->picture->menu = [this, i](const QPoint& at) { stopMenu(i, at); };
        v->addWidget(c->picture);
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        c->number = new QLabel(QString::number(i + 1), c->box);
        QFont bold = c->number->font();
        bold.setBold(true);
        c->number->setFont(bold);
        row->addWidget(c->number);
        c->title = new QLineEdit(q(st.title), c->box);
        c->title->setObjectName(QStringLiteral("boardTitle%1").arg(i + 1));
        c->title->installEventFilter(this);
        connect(c->title, &QLineEdit::editingFinished, this, [this] { commitTexts(); });
        row->addWidget(c->title, 1);
        v->addLayout(row);
        c->caption = new QPlainTextEdit(q(st.caption), c->box);
        c->caption->setObjectName(QStringLiteral("boardCaption%1").arg(i + 1));
        c->caption->setPlaceholderText(qtr("What to see here"));
        c->caption->setTabChangesFocus(true);
        c->caption->setMinimumHeight(48);
        c->caption->installEventFilter(this);
        connect(c->caption, &QPlainTextEdit::textChanged, this, [this] {
            if (!m_filling) m_captions->start();
        });
        v->addWidget(c->caption, 1);
        auto* foot = new QHBoxLayout;
        c->way = new QLabel(c->box);
        c->way->setObjectName(QStringLiteral("boardWay%1").arg(i + 1));
        foot->addWidget(c->way, 1);
        c->hold = new QDoubleSpinBox(c->box);
        c->hold->setObjectName(QStringLiteral("boardHold%1").arg(i + 1));
        c->hold->setRange(0, 3600);
        c->hold->setDecimals(1);
        c->hold->setSuffix(qtr(" s"));
        c->hold->setValue(st.hold);
        c->hold->setToolTip(qtr("Stays on screen this long, once the camera is there"));
        c->hold->setFocusPolicy(Qt::StrongFocus);
        c->hold->installEventFilter(this);
        QDoubleSpinBox* hold = c->hold;
        connect(hold, &QDoubleSpinBox::editingFinished, this, [this, i, hold] {
            commitTexts();
            change([&](Show& s) {
                if (i >= int(s.stops.size()) || s.stops[size_t(i)].hold == hold->value()) return false;
                s.stops[size_t(i)].hold = hold->value();
                return true;
            }, qtr("Presentation: edit a stop"));
        });
        foot->addWidget(c->hold);
        v->addLayout(foot);
        m_cards.push_back(c);
    }
    m_filling = false;
}

// What the cards say beside the fields, and the bar.
void PresentationBoard::fill()
{
    const int n = int(m_show.stops.size());
    m_summary->setText(n == 0 ? QString() : showStopsText(int(n)) + QStringLiteral(" · ") + showTimeText(showSeconds(m_show)));
    const auto list = showSections(m_show);
    for (size_t i = 0; i < m_headers.size() && i < list.size(); ++i)
        m_headers[i]->sum->setText(showStopsText(int(list[i].count)) + QStringLiteral(" · ") + showTimeText(list[i].seconds));
    for (int i = 0; i < int(m_cards.size()); ++i) {
        const ShowStop& st = m_show.stops[size_t(i)];
        Card* c = m_cards[size_t(i)];
        c->title->setPlaceholderText(q(st.view));
        c->way->setText(i == 0 ? qtr("Starts here")
                               : st.transition == "cut" ? showTransitionText(st.transition)
                                                        : showTransitionText(st.transition) + u' ' + showTimeText(st.glide));
        c->box->setStyleSheet(QStringLiteral("QFrame#%1 { background: palette(base); border: %2px solid %3; border-radius: 6px; }")
                                  .arg(c->box->objectName()).arg(i == m_current ? 2 : 1)
                                  .arg(i == m_current ? QStringLiteral("#17191C") : QStringLiteral("#D5D8DC")));
    }
    fillPictures();
    place();
}

void PresentationBoard::fillPictures()
{
    int old = 0;
    for (int i = 0; i < int(m_cards.size()); ++i) {
        m_cards[size_t(i)]->picture->update();
        old += pictureStale(i) && dn::namedViewIndex(m_doc.namedViews(), m_show.stops[size_t(i)].view) >= 0;
    }
    const bool any = !m_show.stops.empty();
    m_add->setEnabled(!m_busy);
    m_named->setEnabled(!m_busy);
    m_update->setEnabled(!m_busy && old > 0);
    m_update->setText(old > 0 ? qtr("Update Pictures (%1)").arg(old) : qtr("Update Pictures"));
    m_play->setEnabled(!m_busy && any);
    m_export->setEnabled(!m_busy && any);
}

void PresentationBoard::place()
{
    if (!m_scroll) return;
    const int w = m_scroll->viewport()->width();
    const int cols = std::max(1, (w - 2 * kEdge + kGap) / (kCardW + kGap));
    int y = 8;
    const auto list = showSections(m_show);
    const bool heads = !m_headers.empty();
    for (size_t s = 0; s < list.size(); ++s) {
        if (heads) {
            m_headers[s]->box->setGeometry(kEdge, y, w - 2 * kEdge, kHeaderH);
            m_headers[s]->box->show();
            y += kHeaderH + 4;
        }
        const bool folded = heads && m_folded.contains(q(list[s].name));
        for (int k = 0; k < list[s].count; ++k) {
            QFrame* box = m_cards[size_t(list[s].first + k)]->box;
            box->setVisible(!folded);
            if (!folded) box->move(kEdge + (k % cols) * (kCardW + kGap), y + (k / cols) * (kCardH + kGap));
        }
        if (!folded) y += (list[s].count + cols - 1) / cols * (kCardH + kGap);
    }
    const bool empty = m_show.stops.empty();
    m_canvas->resize(w, std::max(y + 8, empty ? m_scroll->viewport()->height() : 0));
    m_empty->setGeometry(m_canvas->rect().adjusted(60, 0, -60, 0));
    m_empty->setVisible(empty);
}

void PresentationBoard::setCurrent(int i)
{
    if (i == m_current || i < 0 || i >= int(m_show.stops.size())) return;
    m_current = i;
    fill();
    if (i < int(m_cards.size()) && m_cards[size_t(i)]->box->isVisible()) m_scroll->ensureWidgetVisible(m_cards[size_t(i)]->box, 10, 10);
}

void PresentationBoard::choose(int i)
{
    if (i == m_current) return;
    setCurrent(i);
    if (m_hooks.chosen && m_current == i) m_hooks.chosen(i);
}

// ---------------------------------------------------------------- changes
void PresentationBoard::addStops(const std::vector<std::string>& views, const QString& undoName)
{
    const int at = m_current >= 0 ? m_current + 1 : int(m_show.stops.size());
    change([&](Show& s) {
        int k = std::min(at, int(s.stops.size()));
        const std::string section = k > 0 ? s.stops[size_t(k - 1)].section : std::string();
        for (const std::string& v : views) {
            ShowStop st;
            st.view = v;
            st.section = section;
            s.stops.insert(s.stops.begin() + k++, st);
        }
        return !views.empty();
    }, undoName);
    setCurrent(at + int(views.size()) - 1);
}

void PresentationBoard::addNamedViews()
{
    if (m_busy) return;
    commitTexts();
    if (m_doc.namedViews().empty())
        return message(qtr("The model has no named views yet: turn the render window's view and press Add View."), true);
    QDialog d(this);
    d.setWindowTitle(qtr("Stops from Named Views"));
    auto* v = new QVBoxLayout(&d);
    v->addWidget(new QLabel(qtr("Each view checked becomes a stop, in this order:"), &d));
    auto* list = new QListWidget(&d);
    list->setObjectName(QStringLiteral("boardNamedList"));
    for (const dn::NamedView& nv : m_doc.namedViews()) {
        auto* it = new QListWidgetItem(q(nv.name), list);
        const bool in = std::any_of(m_show.stops.begin(), m_show.stops.end(), [&](const ShowStop& s) { return s.view == nv.name; });
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(in ? Qt::Unchecked : Qt::Checked);  // those not in it yet
    }
    v->addWidget(list);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, &d);
    auto* ok = box->addButton(qtr("Add Stops"), QDialogButtonBox::AcceptRole);
    ok->setObjectName(QStringLiteral("boardNamedAdd"));
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(box);
    d.resize(360, 420);
    if (d.exec() != QDialog::Accepted) return;
    std::vector<std::string> views;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked) views.push_back(list->item(i)->text().toStdString());
    if (views.empty()) return;
    addStops(views, qtr("Presentation: add stops from named views"));
    updatePictures(false);
}

void PresentationBoard::removeStop(int i)
{
    if (m_busy) return;
    commitTexts();
    change([&](Show& s) {
        if (i < 0 || i >= int(s.stops.size())) return false;
        s.stops.erase(s.stops.begin() + i);
        return true;
    }, qtr("Presentation: remove a stop"));
    message(qtr("Stop %1 removed (its named view stays); Undo brings it back.").arg(i + 1));
}

void PresentationBoard::beginSection(int i)
{
    commitTexts();
    const auto list = showSections(m_show);
    std::string name;
    for (int k = int(list.size()) + (hasSections(m_show) ? 0 : 1); name.empty(); ++k) {
        const std::string t = qtr("Section %1").arg(k).toStdString();
        if (std::none_of(list.begin(), list.end(), [&](const ShowSection& s) { return s.name == t; })) name = t;
    }
    change([&](Show& s) { return startSection(s, i, name); }, qtr("Presentation: start a section"));
    // its name is what to write next
    const auto now = showSections(m_show);
    for (size_t k = 0; k < now.size() && k < m_headers.size(); ++k)
        if (now[k].first == i) {
            m_headers[k]->name->setFocus();
            m_headers[k]->name->selectAll();
        }
}

void PresentationBoard::stopMenu(int i, const QPoint& global)
{
    if (m_busy) return;
    choose(i);
    commitTexts();
    QMenu menu(this);
    QAction* look = menu.addAction(qtr("Show in Render Window"));
    QAction* from = menu.addAction(qtr("Play from Here"));
    menu.addSeparator();
    QAction* sec = menu.addAction(qtr("Start a Section Here"));
    menu.addSeparator();
    QAction* dup = menu.addAction(qtr("Duplicate"));
    QAction* del = menu.addAction(qtr("Remove"));
    for (const ShowSection& s : showSections(m_show))
        if (s.first == i && !s.name.empty()) sec->setEnabled(false);
    QAction* a = menu.exec(global);
    if (a == look && m_hooks.preview) m_hooks.preview(i);
    else if (a == from && m_hooks.play) m_hooks.play(i);
    else if (a == sec) beginSection(i);
    else if (a == del) removeStop(i);
    else if (a == dup)
        change([&](Show& s) {
            if (i >= int(s.stops.size())) return false;
            const ShowStop copy = s.stops[size_t(i)];
            s.stops.insert(s.stops.begin() + i + 1, copy);
            return true;
        }, qtr("Presentation: duplicate a stop"));
}

// ---------------------------------------------------------------- dragging
void PresentationBoard::dragPress(int stop, int section, const QPoint& global)
{
    if (m_busy) return;
    m_pressStop = stop;
    m_pressSection = section;
    m_pressAt = global;
    m_dragging = false;
}

void PresentationBoard::dragMove(const QPoint& global)
{
    if (m_pressStop < 0 && m_pressSection < 0) return;
    if (!m_dragging) {
        if ((global - m_pressAt).manhattanLength() < 8) return;
        // the texts first: keeping them may lay the cards out again
        const int stop = m_pressStop, section = m_pressSection;
        commitTexts();
        m_pressStop = stop;
        m_pressSection = section;
        m_dragging = true;
    }
    const QPoint at = m_canvas->mapFromGlobal(global);
    m_scroll->ensureVisible(at.x(), at.y(), 0, 40);
    findDrop(at);
    m_mark->setGeometry(m_dropMark);
    m_mark->show();
    m_mark->raise();
}

void PresentationBoard::findDrop(const QPoint& at)
{
    const auto list = showSections(m_show);
    m_dropBefore = -1;
    if (m_pressSection >= 0) {
        // between sections: before the first whose middle is below the mouse
        int k = 0, y = 8;
        for (; k < int(list.size()); ++k) {
            const int top = m_headers[size_t(k)]->box->y();
            const int bottom = k + 1 < int(list.size()) ? m_headers[size_t(k + 1)]->box->y() : m_canvas->height() - 8;
            y = top;
            if (at.y() < (top + bottom) / 2) break;
            y = bottom;
        }
        m_dropBefore = k;
        m_dropMark = QRect(kEdge, y - 4, m_canvas->width() - 2 * kEdge, 4);
        return;
    }
    // on a section's line: into it, at its start (folded: at its end)
    for (size_t s = 0; s < m_headers.size() && s < list.size(); ++s) {
        const QRect r = m_headers[s]->box->geometry();
        if (!r.contains(at)) continue;
        const bool folded = m_folded.contains(q(list[s].name));
        m_dropBefore = list[s].first + (folded ? list[s].count : 0);
        m_dropSection = list[s].name;
        m_dropMark = QRect(r.x(), r.bottom() - 3, r.width(), 4);
        return;
    }
    // beside the nearest card, in its section
    int best = -1;
    long long bestD = 0;
    for (int i = 0; i < int(m_cards.size()); ++i) {
        if (!m_cards[size_t(i)]->box->isVisibleTo(m_canvas)) continue;
        const QRect r = m_cards[size_t(i)]->box->geometry();
        const long long dx = std::max({r.left() - at.x(), at.x() - r.right(), 0}), dy = std::max({r.top() - at.y(), at.y() - r.bottom(), 0});
        const long long d = dx * dx + 4 * dy * dy;  // the same row first
        if (best < 0 || d < bestD) { best = i; bestD = d; }
    }
    if (best < 0) return;
    const QRect r = m_cards[size_t(best)]->box->geometry();
    const bool after = at.x() > r.center().x();
    m_dropBefore = best + (after ? 1 : 0);
    m_dropSection = m_show.stops[size_t(best)].section;
    m_dropMark = QRect(after ? r.right() + kGap / 2 - 1 : r.left() - kGap / 2 - 2, r.y(), 4, r.height());
}

void PresentationBoard::dragRelease(const QPoint& global)
{
    const int stop = m_pressStop, section = m_pressSection;
    const bool dragged = m_dragging;
    m_pressStop = m_pressSection = -1;
    m_dragging = false;
    m_mark->hide();
    if (!dragged || m_busy) return;
    if (documentShow(m_doc) == m_show) {
        m_pressSection = section;
        findDrop(m_canvas->mapFromGlobal(global));
        m_pressSection = -1;
    } else {
        return refresh();  // changed meanwhile (an AI client, an undo): not dropped on a list that is no longer there
    }
    if (m_dropBefore < 0) return;
    const int before = m_dropBefore;
    const std::string into = m_dropSection;
    if (section >= 0) return change([&](Show& s) { return moveSection(s, section, before); }, qtr("Presentation: move a section"));
    int at = stop;
    change([&](Show& s) { return moveStop(s, stop, before, into, &at); }, qtr("Presentation: reorder"));
    choose(at);
}

// ---------------------------------------------------------------- pictures
QPixmap PresentationBoard::pictureOf(int i) const
{
    if (i < 0 || i >= int(m_keys.size())) return {};
    const auto it = m_pictures.constFind(q(m_keys[size_t(i)]));
    if (it != m_pictures.constEnd()) return *it;
    return m_pictures.value(m_lastOf.value(q(m_show.stops[size_t(i)].view)));
}

bool PresentationBoard::hasPicture(int i) const { return !pictureOf(i).isNull(); }

bool PresentationBoard::pictureStale(int i) const { return i >= 0 && i < int(m_keys.size()) && !m_pictures.contains(q(m_keys[size_t(i)])); }

void PresentationBoard::setBusy(bool on)
{
    m_busy = on;
    m_progress->setVisible(on);
    m_cancel->setVisible(on);
    fillPictures();
}

void PresentationBoard::message(const QString& text, bool trouble)
{
    QPalette p = palette();
    p.setColor(QPalette::WindowText, trouble ? kRed.darker(115) : kSoft);
    m_message->setPalette(p);
    m_message->setText(text);
    m_message->setVisible(!text.isEmpty());
}

void PresentationBoard::updatePictures(bool stale)
{
    if (m_busy || !m_hooks.pictures) return;
    refresh();
    std::vector<int> which;
    QSet<QString> asked;
    for (int i = 0; i < int(m_show.stops.size()); ++i) {
        const QString view = q(m_show.stops[size_t(i)].view), key = q(m_keys[size_t(i)]);
        if (dn::namedViewIndex(m_doc.namedViews(), view.toStdString()) < 0 || !pictureStale(i) || asked.contains(key)) continue;
        if (!stale && (hasPicture(i) || m_tried.contains(view))) continue;
        asked.insert(key);
        which.push_back(i);
    }
    if (which.empty()) return;
    const Show show = m_show;
    const std::vector<std::string> keys = m_keys;
    for (int i : which) m_tried.insert(q(show.stops[size_t(i)].view));
    m_cancelled = false;
    m_progress->setRange(0, int(which.size()));
    m_progress->setValue(0);
    message(qtr("Drawing the pictures in the render window..."));
    setBusy(true);
    const QPointer<PresentationBoard> self(this);
    QString why;
    int done = 0;
    const bool ok = m_hooks.pictures(show, which, QSize(640, 360), [&, self](int i, const QImage& img) {
        if (!self) return false;
        const QString key = q(keys[size_t(i)]);
        m_pictures.insert(key, QPixmap::fromImage(img));
        m_lastOf.insert(q(show.stops[size_t(i)].view), key);
        m_progress->setValue(++done);
        if (i < int(m_cards.size())) m_cards[size_t(i)]->picture->update();
        return !m_cancelled;
    }, &why);
    if (!self) return;
    setBusy(false);
    refresh();
    fillPictures();
    if (ok) message({});
    else if (m_cancelled) message(qtr("Stopped after %1 of %2 pictures.").arg(done).arg(which.size()));
    else message(qtr("The pictures were not drawn: %1").arg(why), true);
}

// ---------------------------------------------------------------- the sheets
void PresentationBoard::exportDialog()
{
    if (m_busy) return;
    commitTexts();
    refresh();
    if (m_show.stops.empty()) return message(qtr("The presentation has no stops yet."), true);
    static SheetOptions kept;  // as last chosen, while the program runs
    SheetOptions o = kept;
    o.project = m_hooks.project ? m_hooks.project().toStdString() : std::string();
    QDialog d(this);
    d.setObjectName(QStringLiteral("boardExportDialog"));
    d.setWindowTitle(qtr("Export Storyboard PDF"));
    auto* h = new QHBoxLayout(&d);
    auto* left = new QVBoxLayout;
    auto* form = new QFormLayout;
    auto* project = new QLineEdit(q(o.project), &d);
    project->setObjectName(QStringLiteral("sheetProject"));
    form->addRow(qtr("Project name"), project);
    auto* paper = new QComboBox(&d);
    paper->setObjectName(QStringLiteral("sheetPaper"));
    paper->addItem(QStringLiteral("A4"), QStringLiteral("a4"));
    paper->addItem(QStringLiteral("A3"), QStringLiteral("a3"));
    paper->addItem(qtr("16:9 screen"), QStringLiteral("16x9"));
    paper->setCurrentIndex(paper->findData(q(o.paper)));
    form->addRow(qtr("Paper"), paper);
    auto* per = new QComboBox(&d);
    per->setObjectName(QStringLiteral("sheetPerPage"));
    per->addItem(qtr("3: room for long texts"), 3);
    per->addItem(QStringLiteral("6"), 6);
    per->addItem(qtr("9: the whole at a glance"), 9);
    per->setCurrentIndex(per->findData(o.perPage));
    form->addRow(qtr("Stops on a page"), per);
    auto check = [&](const char* name, const QString& text, bool on) {
        auto* c = new QCheckBox(text, &d);
        c->setObjectName(QString::fromLatin1(name));
        c->setChecked(on);
        form->addRow(QString(), c);
        return c;
    };
    auto* time = check("sheetTime", qtr("Time of each stop"), o.showTime);
    auto* way = check("sheetTransition", qtr("How the camera gets there"), o.showTransition);
    auto* date = check("sheetDate", qtr("Date"), o.showDate);
    auto* pages = check("sheetSectionPages", qtr("Each section starts a page"), o.sectionPages);
    pages->setVisible(hasSections(m_show));
    left->addLayout(form);
    left->addStretch(1);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, &d);
    auto* save = box->addButton(qtr("Export..."), QDialogButtonBox::AcceptRole);
    save->setObjectName(QStringLiteral("sheetExport"));
    save->setDefault(true);
    left->addWidget(box);
    h->addLayout(left);
    auto* right = new QVBoxLayout;
    auto* view = new SheetPreview(&d);
    view->setObjectName(QStringLiteral("sheetPreview"));
    view->setMinimumSize(640, 460);
    right->addWidget(view, 1);
    auto* turn = new QHBoxLayout;
    auto* back = new QToolButton(&d);
    back->setObjectName(QStringLiteral("sheetBack"));
    back->setArrowType(Qt::LeftArrow);
    auto* next = new QToolButton(&d);
    next->setObjectName(QStringLiteral("sheetNext"));
    next->setArrowType(Qt::RightArrow);
    auto* which = new QLabel(&d);
    which->setObjectName(QStringLiteral("sheetPage"));
    turn->addStretch(1);
    turn->addWidget(back);
    turn->addWidget(which);
    turn->addWidget(next);
    turn->addStretch(1);
    right->addLayout(turn);
    h->addLayout(right, 1);

    int page = 0;
    SheetLayout layout = showSheetLayout(m_show, o);
    const QString today = QLocale(dn::currentLanguage()).toString(QDate::currentDate(), QLocale::ShortFormat);
    auto read = [&] {
        o.project = project->text().toStdString();
        o.paper = paper->currentData().toString().toStdString();
        o.perPage = per->currentData().toInt();
        o.showTime = time->isChecked();
        o.showTransition = way->isChecked();
        o.showDate = date->isChecked();
        o.sectionPages = pages->isChecked() && hasSections(m_show);
        layout = showSheetLayout(m_show, o);
        page = std::clamp(page, 0, int(layout.pages.size()) - 1);
        which->setText(qtr("Page %1 of %2").arg(page + 1).arg(layout.pages.size()));
        back->setEnabled(page > 0);
        next->setEnabled(page + 1 < int(layout.pages.size()));
        view->update();
    };
    view->draw = [&](QPainter& p, QRectF r) {
        const double w = layout.width * kSheetUnitsPerMm, hh = layout.height * kSheetUnitsPerMm;
        const double s = std::min((r.width() - 8) / w, (r.height() - 8) / hh);
        p.translate((r.width() - w * s) / 2, (r.height() - hh * s) / 2);
        p.fillRect(QRectF(-1, -1, w * s + 2, hh * s + 2), QColor(0xB9, 0xBE, 0xC4));
        p.scale(s, s);
        paintShowSheetPage(p, m_show, layout, o, page, today, [this](int i) { return pictureOf(i).toImage(); }, nullptr);
    };
    connect(project, &QLineEdit::textChanged, &d, read);
    for (QComboBox* c : {paper, per}) connect(c, &QComboBox::activated, &d, read);
    for (QCheckBox* c : {time, way, date, pages}) connect(c, &QCheckBox::toggled, &d, read);
    connect(back, &QToolButton::clicked, &d, [&] { --page; read(); });
    connect(next, &QToolButton::clicked, &d, [&] { ++page; read(); });
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    QString path;
    connect(box, &QDialogButtonBox::accepted, &d, [&] {
        QString name = QString::fromStdString(o.project).simplified();
        name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]+")), QStringLiteral("_"));
        const QString start = QDir(m_hooks.folder ? m_hooks.folder() : QDir::homePath()).filePath((name.isEmpty() ? qtr("Storyboard") : name + u' ' + qtr("Storyboard")) + QStringLiteral(".pdf"));
        path = QFileDialog::getSaveFileName(&d, qtr("Export Storyboard PDF"), start, QStringLiteral("PDF (*.pdf)"));
        if (path.isEmpty()) return;
        if (!path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) path += QStringLiteral(".pdf");
        d.accept();
    });
    read();
    d.resize(1040, 620);
    const QPointer<PresentationBoard> self(this);
    const int answer = d.exec();
    if (!self || answer != QDialog::Accepted || path.isEmpty() || !m_hooks.exportSheets) return;
    kept = o;
    m_cancelled = false;
    m_progress->setRange(0, int(m_show.stops.size()));
    m_progress->setValue(0);
    message(qtr("Drawing the pictures for the PDF..."));
    setBusy(true);
    QString said, why;
    const bool ok = m_hooks.exportSheets(path, o, [self, this](int done, int total) {
        if (!self) return false;
        m_progress->setRange(0, total);
        m_progress->setValue(done);
        return !m_cancelled;
    }, &said, &why);
    if (!self) return;
    setBusy(false);
    if (ok) message(said);
    else if (m_cancelled) message(qtr("Stopped: no PDF was written."));
    else message(why, true);
}

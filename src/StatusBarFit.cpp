// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "StatusBarFit.h"

#include <QEvent>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QScopedValueRollback>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

#include "Language.h"
#include "PickModeSwitch.h"

namespace {

constexpr int kEdge = 4;           // the status bar's own margin at its left, and a little to spare
constexpr int kBadgeMargin = 6;    // right of the AI mark, at the window's edge
constexpr int kLayerText = 110;    // a long layer name shortened to this
constexpr int kWidestFloor = 1280;  // the bar never asks the window for more

// As wide as the layout makes it when there is room.
int naturalWidth(const QWidget* w)
{
    w->ensurePolished();
    return std::clamp(w->sizeHint().expandedTo(w->minimumSizeHint()).width(), w->minimumWidth(), w->maximumWidth());
}

int layerTextWidth(const QToolButton* b, const QString& text) { return b->fontMetrics().size(Qt::TextShowMnemonic, text).width(); }

QString shortLayer(const QToolButton* b, const QString& full) { return b->fontMetrics().elidedText(full, Qt::ElideMiddle, kLayerText); }

// The row the status bar's widgets are in: QStatusBar lays it inside another layout (how deep depends on its size grip).
const QLayout* rowOf(const QLayout* l)
{
    if (!l) return nullptr;
    for (int i = 0; i < l->count(); ++i)
        if (l->itemAt(i)->widget()) return l;
    for (int i = 0; i < l->count(); ++i)
        if (const QLayout* in = rowOf(l->itemAt(i)->layout())) return in;
    return nullptr;
}

int gapOf(const QStatusBar* bar)
{
    const QLayout* l = rowOf(bar->layout());
    return l ? std::max(0, l->spacing()) : 6;
}

}  // namespace

// ---------------------------------------------------------------- the readout

QString ElidedLabel::shownText() const
{
    const QRect r = contentsRect();
    return fontMetrics().horizontalAdvance(text()) <= r.width() ? text() : fontMetrics().elidedText(text(), Qt::ElideRight, r.width());
}

void ElidedLabel::paintEvent(QPaintEvent* e)
{
    if (fontMetrics().horizontalAdvance(text()) <= contentsRect().width()) return QLabel::paintEvent(e);
    QPainter p(this);
    style()->drawItemText(&p, contentsRect(), int(alignment()), palette(), isEnabled(), shownText(), foregroundRole());
}

// ---------------------------------------------------------------- the order

// The least used first. The names on the pick mode switch fold before anything goes (its icons, the yellow one and the
// tooltips stay), then the "CPlane" caption before the coordinates; the switch's last name and a long layer name are the
// last to give way.
const QStringList& StatusBarFit::dropOrder()
{
    static const QStringList order = {
        QStringLiteral("cplaneCaption"),        // the coordinates read without it
        QStringLiteral("planarButton"),
        QStringLiteral("recordHistoryButton"),
        QStringLiteral("autoCPlaneButton"),
        QStringLiteral("dragModeButton"),
        QStringLiteral("filterButton"),         // the Selection Filter panel has its command too
        QStringLiteral("rotateSnap"),
        QStringLiteral("smartTrackButton"),
        QStringLiteral("symmetryButton"),
        QStringLiteral("softButton"),
        QStringLiteral("sketchButton"),
    };
    return order;
}

struct StatusBarFit::Step {
    enum Kind { Names, Hide, Layer } kind;
    QWidget* w;
    PickModeSwitch::Names names = PickModeSwitch::Names::All;
    int saves = 0;
};

StatusBarFit::StatusBarFit(QStatusBar* bar, PickModeSwitch* pickMode, QToolButton* layer, ElidedLabel* readout)
    : QObject(bar), m_bar(bar), m_pickMode(pickMode), m_layer(layer), m_readout(readout)
{
    m_more = new QToolButton(bar);
    m_more->setObjectName(QStringLiteral("statusMore"));
    m_more->setText(QStringLiteral("»"));
    m_more->setAutoRaise(true);
    m_more->setFocusPolicy(Qt::NoFocus);
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_more->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0px; }"
                                         "QToolButton[on=\"true\"] { font-weight: bold; background: #dcdcdc; }"));
    auto* menu = new QMenu(m_more);
    menu->setToolTipsVisible(true);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] { fillMenu(menu); });
    m_more->setMenu(menu);
    bar->addWidget(m_more);  // the last of the switches
    m_more->hide();
    m_release = new QTimer(this);
    m_release->setObjectName(QStringLiteral("release"));
    m_release->setSingleShot(true);
    m_release->setInterval(1500);
    connect(m_release, &QTimer::timeout, this, [this] {
        m_held = 0;
        refit();
    });
    connect(bar, &QStatusBar::messageChanged, this, [this](const QString& now) {
        if (now.isEmpty()) QTimer::singleShot(0, this, [this] { refit(); });
    });
    bar->installEventFilter(this);
    refit();
}

QList<QWidget*> StatusBarFit::items() const
{
    QList<QWidget*> out;
    if (const QLayout* l = rowOf(m_bar->layout()))
        for (int i = 0; i < l->count(); ++i)
            if (QWidget* w = l->itemAt(i)->widget()) out << w;
    return out;
}

QList<StatusBarFit::Step> StatusBarFit::steps() const
{
    using Names = PickModeSwitch::Names;
    const int gap = gapOf(m_bar);
    const QList<QWidget*> all = items();
    QList<Step> out;
    out << Step{Step::Names, m_pickMode, Names::Active, m_pickMode->roomFor(Names::All) - m_pickMode->roomFor(Names::Active)};
    for (const QString& name : dropOrder())
        for (QWidget* w : all)
            if (w->objectName() == name) out << Step{Step::Hide, w, Names::All, naturalWidth(w) + gap};
    const QString full = m_layer->property("fullText").toString();
    if (const int saves = layerTextWidth(m_layer, full) - layerTextWidth(m_layer, shortLayer(m_layer, full)); saves > 0)
        out << Step{Step::Layer, m_layer, Names::All, saves};
    out << Step{Step::Names, m_pickMode, Names::None, m_pickMode->roomFor(Names::Active) - m_pickMode->roomFor(Names::None)};
    return out;
}

void StatusBarFit::refit()
{
    if (m_busy) return;
    const QScopedValueRollback<bool> busy(m_busy, true);
    const int gap = gapOf(m_bar);
    const QList<QWidget*> all = items();
    const int slotAt = m_slot ? int(all.indexOf(m_slot.data())) : -1;
    int right = 0;  // what stands right of the AI mark's slot (BlockEdit's bar, the callouts hidden)
    if (slotAt >= 0)
        for (int i = slotAt + 1; i < all.size(); ++i)
            if (!all[i]->isHidden()) right += naturalWidth(all[i]) + gap;
    if (!m_bar->currentMessage().isEmpty()) {  // a passing message: the bar hides the rest itself; again when it goes
        placeBadge(0, right);
        return;
    }

    // Everything at its full width, whatever is left out now.
    const QList<Step> order = steps();
    auto droppable = [&](const QWidget* w) { return std::any_of(order.begin(), order.end(), [w](const Step& s) { return s.kind == Step::Hide && s.w == w; }); };
    int content = kEdge;
    for (int i = 0; i < all.size(); ++i) {
        QWidget* w = all[i];
        if (w == m_readout) content += gap;  // its width is counted below
        if (w == m_more || w == m_slot || w == m_readout || (slotAt >= 0 && i > slotAt)) continue;
        if (w == m_pickMode) content += m_pickMode->roomFor(PickModeSwitch::Names::All) + gap;
        else if (w == m_layer) content += naturalWidth(w) + layerTextWidth(m_layer, m_layer->property("fullText").toString()) - layerTextWidth(m_layer, m_layer->text()) + gap;
        else if (droppable(w) || !w->isHidden()) content += naturalWidth(w) + gap;
    }
    const int badge = m_badgeOn && m_badge ? (m_under ? m_under().width() : naturalWidth(m_badge)) + kBadgeMargin : 0;
    const int more = naturalWidth(m_more) + gap;
    const QString text = m_readout->text();
    if (!text.isEmpty()) {
        m_held = std::max(m_held, m_readout->fontMetrics().horizontalAdvance(text) + 4);
        m_release->stop();
    } else if (m_held && !m_release->isActive()) {
        m_release->start();
    }
    const int room = m_bar->width() - badge - right;
    // The fewest steps that make room for all of it and a readout of `readout` pixels; all of them when that is not enough.
    auto fit = [&](int readout, int& width) {
        int n = 0;
        bool anyOut = false;
        width = content + readout;
        while (width > room && n < order.size()) {
            const Step& s = order[n++];
            width -= s.saves;
            if (s.kind == Step::Hide && qobject_cast<QToolButton*>(s.w) && !anyOut) {
                anyOut = true;
                width += more;
            }
        }
        return n;
    };
    int width = 0;
    const int count = fit(std::max(kReadout, m_held), width);
    int least = content + kReadout + more + badge + right;
    for (const Step& s : order) least -= s.saves;
    if (least = std::min(least, kWidestFloor); m_bar->minimumWidth() != least) m_bar->setMinimumWidth(least);
    apply(count, order);
    placeBadge(std::min(width, room), right);
}

void StatusBarFit::apply(int count, const QList<Step>& order)
{
    auto names = PickModeSwitch::Names::All;
    bool layerShort = false, on = false;
    QStringList out;
    for (int i = 0; i < order.size(); ++i) {
        const Step& s = order[i];
        const bool done = i < count;
        if (s.kind == Step::Names && done) names = s.names;
        if (s.kind == Step::Layer && done) layerShort = true;
        if (s.kind != Step::Hide) continue;
        if (s.w->isHidden() != done) s.w->setVisible(!done);
        if (const auto* b = qobject_cast<QToolButton*>(s.w); b && done) {
            out << b->text();
            on = on || (b->isCheckable() && b->isChecked());
        }
    }
    m_pickMode->setMostNames(names);
    const QString full = m_layer->property("fullText").toString();
    if (const QString t = layerShort ? shortLayer(m_layer, full) : full; !full.isEmpty() && m_layer->text() != t) m_layer->setText(t);
    if (m_more->isHidden() != out.isEmpty()) m_more->setVisible(!out.isEmpty());
    if (m_more->property("on").toBool() != on) {
        m_more->setProperty("on", on);
        m_more->style()->unpolish(m_more);
        m_more->style()->polish(m_more);
    }
    if (const QString tip = qtr("More switches, for which the window is too narrow: %1").arg(out.join(QStringLiteral(", "))); m_more->toolTip() != tip)
        m_more->setToolTip(tip);
}

// ---------------------------------------------------------------- the AI mark

void StatusBarFit::setBadge(QWidget* badge, QWidget* slot, std::function<QRect()> under)
{
    m_badge = badge;
    m_slot = slot;
    m_under = std::move(under);
    refit();
}

void StatusBarFit::showBadge(bool on)
{
    m_badgeOn = on;
    if (m_badge) m_badge->setVisible(on);
    if (m_slot) m_slot->setVisible(on);
    refit();
}

void StatusBarFit::placeBadge(int contentEnd, int right)
{
    if (!m_badgeOn || !m_badge || !m_slot || !m_under) return;
    const QRect want = m_under();
    const int last = m_bar->width() - right - want.width() - kBadgeMargin;  // the farthest right it can stand
    const int x = std::min(std::max(want.x(), contentEnd), std::max(0, last));
    // As tall as the bar's other buttons, level with them.
    const int h = m_layer->sizeHint().height();
    m_badge->setGeometry(x, (m_bar->height() - h) / 2, want.width(), h);
    m_badge->raise();
    if (const int w = std::max(0, m_bar->width() - right - x); m_slot->minimumWidth() != w || m_slot->maximumWidth() != w) m_slot->setFixedWidth(w);
}

// ---------------------------------------------------------------- the » menu

QList<QToolButton*> StatusBarFit::leftOut() const
{
    QList<QToolButton*> out;
    if (m_more->isHidden()) return out;
    for (QWidget* w : items())
        if (auto* b = qobject_cast<QToolButton*>(w); b && b->isHidden() && dropOrder().contains(b->objectName())) out << b;
    return out;
}

void StatusBarFit::fillMenu(QMenu* menu) const
{
    menu->clear();
    for (QToolButton* b : leftOut()) {
        if (QMenu* sub = b->menu()) {  // Drag: its list
            sub->setTitle(b->text());
            menu->addMenu(sub);
            continue;
        }
        QAction* a = menu->addAction(b->text());
        a->setObjectName(b->objectName());
        a->setToolTip(b->toolTip());
        a->setEnabled(b->isEnabled());
        if (b->isCheckable()) {
            a->setCheckable(true);
            a->setChecked(b->isChecked());
        }
        connect(a, &QAction::triggered, b, [b] { b->click(); });
        if (const auto extra = m_extras.value(b)) extra(menu);
    }
}

bool StatusBarFit::eventFilter(QObject* watched, QEvent* event)
{
    // Before the layout sees them: it then lays out what fits.
    if (watched == m_bar && (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show)) refit();
    return QObject::eventFilter(watched, event);
}

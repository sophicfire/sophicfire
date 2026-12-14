// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39I2 (docs/commands/callout.md §9): the Callouts panel. See CalloutsPanel.h. Its own small controls: round-ended
// chips (kind, filters, degree, align) and square icon buttons (scope), drawn here in the panel's palette so they look
// right in the light and the dark theme; the badges are the viewports' own drawing.
#include "CalloutsPanel.h"

#include <QAbstractButton>
#include <QApplication>
#include <QEvent>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "CalloutView.h"
#include "Language.h"
#include "core/Command.h"
#include "core/Document.h"

namespace {

QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t),
                            float(a.blueF() * (1 - t) + b.blueF() * t), float(a.alphaF() * (1 - t) + b.alphaF() * t));
}

QColor withAlpha(QColor c, int a)
{
    c.setAlpha(a);
    return c;
}

// The panel's colours, from its palette (the app follows the system's light or dark look).
struct Look {
    bool dark = false;
    QColor window, base, ink, soft, faint, line, fill;
};
Look lookOf(const QWidget* w)
{
    Look l;
    const QPalette& p = w->palette();
    l.window = p.color(QPalette::Window);
    l.base = p.color(QPalette::Base);
    l.ink = p.color(QPalette::WindowText);
    l.dark = l.window.lightness() < 128;
    l.soft = mix(l.ink, l.window, 0.42);
    l.faint = mix(l.ink, l.window, 0.62);
    l.line = mix(l.ink, l.window, l.dark ? 0.78 : 0.84);
    l.fill = mix(l.ink, l.window, l.dark ? 0.9 : 0.94);
    return l;
}

dn::Callout badgeOf(int number, dn::CalloutKind kind, bool done)
{
    dn::Callout c;
    c.number = number;
    c.kind = kind;
    c.done = done;
    return c;
}

// A round-ended chip (a dot in a colour and a word) or a square icon button; checkable ones show their state.
class Chip : public QAbstractButton {
public:
    using IconPainter = std::function<void(QPainter&, const QRectF&, const QColor& ink, const QColor& accent)>;
    Chip(const QString& text, QWidget* parent) : QAbstractButton(parent)
    {
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_Hover, true);
    }
    QColor dot;           // valid: a dot before the word
    QColor accent;        // the checked colour (invalid: the ink)
    IconPainter icon;     // set: a square icon button
    QSize sizeHint() const override
    {
        if (icon) return {27, 28};
        QFont f = font();
        f.setPixelSize(12);
        const double w = QFontMetricsF(f).horizontalAdvance(text());
        return {int(std::ceil(w)) + (dot.isValid() ? 30 : 20), 26};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor acc = accent.isValid() ? accent : l.ink;
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const double rad = icon ? 6 : r.height() / 2;
        const bool hover = underMouse() && isEnabled();
        QColor bg = Qt::transparent, edge = l.line;
        if (isChecked()) {
            bg = withAlpha(acc, l.dark ? 62 : 34);
            edge = withAlpha(acc, l.dark ? 200 : 170);
        } else if (hover) {
            bg = l.fill;
        }
        p.setPen(QPen(edge, 1));
        p.setBrush(bg);
        p.drawRoundedRect(r, rad, rad);
        p.setOpacity(isEnabled() ? 1.0 : 0.4);
        if (icon) {
            const QRectF box(r.center().x() - 9, r.center().y() - 9, 18, 18);
            icon(p, box, isChecked() ? (l.dark ? QColor(240, 241, 243) : l.ink) : l.soft, acc);
            return;
        }
        double x = r.left() + 10;
        if (dot.isValid()) {
            p.setPen(Qt::NoPen);
            p.setBrush(dot);
            p.drawEllipse(QPointF(x + 4, r.center().y()), 4, 4);
            x += 12;
        }
        QFont f = font();
        f.setPixelSize(12);
        f.setBold(isChecked());
        p.setFont(f);
        p.setPen(isChecked() || hover ? l.ink : mix(l.ink, l.window, 0.2));
        p.drawText(QRectF(x, r.top(), r.right() - x - 6, r.height()), Qt::AlignVCenter | Qt::AlignLeft, text());
    }
};

std::vector<Chip*> chipsIn(const QObject* o)
{
    std::vector<Chip*> out;
    for (QAbstractButton* b : o->findChildren<QAbstractButton*>())
        if (auto* c = dynamic_cast<Chip*>(b)) out.push_back(c);
    return out;
}
Chip* chipNamed(const QObject* o, const QString& name) { return dynamic_cast<Chip*>(o->findChild<QAbstractButton*>(name)); }

// The callout's badge, as in the viewports.
class Badge : public QWidget {
public:
    explicit Badge(QWidget* parent) : QWidget(parent) { setFixedSize(30, 30); }
    dn::Callout c;
    bool shown = false;

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!shown) return;
        QPainter p(this);
        drawCalloutBadge(p, QPointF(15, 15), 11, c, calloutDarkTheme(), false);
    }
};

// A part of the panel: a softly filled rounded card (no lines between rows).
class Card : public QWidget {
public:
    explicit Card(QWidget* parent) : QWidget(parent) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(l.dark ? mix(l.window, QColor(255, 255, 255), 0.045) : mix(l.window, QColor(255, 255, 255), 0.55));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
    }
};

// ---- the scope icons (18 x 18): an ink box seen from a corner, the part in the kind's colour
struct Iso {
    QPointF f[4], b[4];  // front face, back face (bl, br, tr, tl)
};
Iso isoBox(const QRectF& r)
{
    const double x = r.left() + 1.5, y = r.top() + 1.5, s = 11, d = 4.5;
    Iso c;
    c.f[0] = {x, y + d + s}, c.f[1] = {x + s, y + d + s}, c.f[2] = {x + s, y + d}, c.f[3] = {x, y + d};
    for (int i = 0; i < 4; ++i) c.b[i] = c.f[i] + QPointF(d, -d);
    return c;
}
void drawIso(QPainter& p, const Iso& c, const QColor& ink, double w = 1.2)
{
    p.setPen(QPen(ink, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(QPolygonF({c.f[0], c.f[1], c.f[2], c.f[3]}));
    p.drawPolyline(QPolygonF({c.f[3], c.b[3], c.b[2], c.f[2]}));
    p.drawPolyline(QPolygonF({c.b[2], c.b[1], c.f[1]}));
}
Chip::IconPainter scopeIcon(const QString& scope)
{
    if (scope == u"Face")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            const Iso c = isoBox(r);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(acc, 150));
            p.drawPolygon(QPolygonF({c.f[3], c.f[2], c.b[2], c.b[3]}));
            drawIso(p, c, ink);
        };
    if (scope == u"Edge")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            const Iso c = isoBox(r);
            drawIso(p, c, ink);
            p.setPen(QPen(acc, 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c.f[3], c.f[2]);
        };
    if (scope == u"Vertex")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            const Iso c = isoBox(r);
            drawIso(p, c, ink);
            p.setPen(QPen(Qt::white, 1));
            p.setBrush(acc);
            p.drawEllipse(c.f[2], 2.6, 2.6);
        };
    if (scope == u"Object")
        return [](QPainter& p, const QRectF& r, const QColor&, const QColor& acc) {
            const Iso c = isoBox(r);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(acc, 90));
            p.drawPolygon(QPolygonF({c.f[0], c.f[1], c.b[1], c.b[2], c.b[3], c.f[3]}));
            drawIso(p, c, acc, 1.4);
        };
    if (scope == u"Sphere")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            const QPointF m = r.center();
            p.setPen(QPen(ink, 1.2));
            p.setBrush(withAlpha(acc, 70));
            p.drawEllipse(m, 7.5, 7.5);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(withAlpha(ink, 170), 0.9, Qt::DashLine));
            p.drawEllipse(m, 7.5, 2.6);
            p.setPen(Qt::NoPen);
            p.setBrush(acc);
            p.drawEllipse(m, 1.6, 1.6);
        };
    if (scope == u"Box")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            const Iso c = isoBox(r);
            p.setPen(QPen(withAlpha(acc, 200), 0.9));
            const QPointF mf0 = (c.f[0] + c.f[1]) / 2, mf1 = (c.f[3] + c.f[2]) / 2, mb = (c.b[3] + c.b[2]) / 2;
            p.drawLine(mf0, mf1);
            p.drawLine(mf1, mb);
            p.drawLine((c.f[0] + c.f[3]) / 2, (c.f[1] + c.f[2]) / 2);
            drawIso(p, c, ink, 1.0);
            p.setPen(QPen(ink, 0.9));
            p.setBrush(Qt::white);
            for (const QPointF& q : {c.f[0], c.f[1], c.f[2], c.f[3], c.b[1], c.b[2], c.b[3]}) p.drawRect(QRectF(q - QPointF(1.5, 1.5), QSizeF(3, 3)));
        };
    if (scope == u"Prism")
        return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
            // An L-shaped outline swept up.
            const double x = r.left() + 2, y = r.top() + 9;
            const QPolygonF base({{x, y + 7}, {x + 11, y + 7}, {x + 14, y + 4}, {x + 8, y + 4}, {x + 9.5, y + 2.5}, {x + 4, y + 2.5}});
            QPolygonF top = base.translated(0, -8);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(acc, 120));
            p.drawPolygon(top);
            p.setPen(QPen(ink, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(top);
            p.drawPolyline(QPolygonF({base[5], base[0], base[1], base[2]}));
            for (int i : {0, 1, 2, 5}) p.drawLine(base[i], top[i]);
        };
    // FromObject: a cylinder with a dashed hull round it (the region takes the object's shape).
    return [](QPainter& p, const QRectF& r, const QColor& ink, const QColor& acc) {
        const QPointF m = r.center();
        p.setPen(QPen(ink, 1.1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(m.x(), m.y() - 4), 4.2, 1.6);
        p.drawLine(QPointF(m.x() - 4.2, m.y() - 4), QPointF(m.x() - 4.2, m.y() + 4));
        p.drawLine(QPointF(m.x() + 4.2, m.y() - 4), QPointF(m.x() + 4.2, m.y() + 4));
        p.drawArc(QRectF(m.x() - 4.2, m.y() + 2.4, 8.4, 3.2), 180 * 16, 180 * 16);
        p.setPen(QPen(acc, 1.2, Qt::DashLine, Qt::RoundCap));
        p.drawRoundedRect(QRectF(m.x() - 7.5, m.y() - 8, 15, 16), 4, 4);
    };
}

const char* const kScopes[] = {"Face", "Edge", "Vertex", "Object", "Sphere", "Box", "Prism", "FromObject"};
QString scopeWords(const QString& s)
{
    if (s == u"Face") return qtr("Face");
    if (s == u"Edge") return qtr("Edge");
    if (s == u"Vertex") return qtr("Vertex");
    if (s == u"Object") return qtr("Whole object");
    if (s == u"Sphere") return qtr("Sphere");
    if (s == u"Box") return qtr("Cage box");
    if (s == u"Prism") return qtr("Prism");
    return qtr("From an object");
}
QString scopeTip(const QString& s)
{
    if (s == u"Face") return qtr("Faces: click a face, Shift+click more");
    if (s == u"Edge") return qtr("Edges: click an edge, Shift+click more");
    if (s == u"Vertex") return qtr("Corners: click near a corner");
    if (s == u"Object") return qtr("The whole object clicked");
    if (s == u"Sphere") return qtr("A sphere: its centre, then its radius");
    if (s == u"Box") return qtr("A box of control points (a cage): two corners, then its height");
    if (s == u"Prism") return qtr("A prism: click its outline, Enter, then its height");
    return qtr("The shape of a closed object clicked");
}

QString kindWords(dn::CalloutKind k) { return k == dn::CalloutKind::Keep ? qtr("Keep") : k == dn::CalloutKind::Ask ? qtr("Ask") : qtr("Change"); }
const char* kindOption(dn::CalloutKind k) { return k == dn::CalloutKind::Keep ? "Keep" : k == dn::CalloutKind::Ask ? "Ask" : "Change"; }

QLabel* heading(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setPixelSize(11);
    f.setBold(true);
    l->setFont(f);
    return l;
}

QPushButton* flatButton(const QString& text, const char* name, QWidget* parent)
{
    auto* b = new QPushButton(text, parent);
    b->setObjectName(QString::fromLatin1(name));
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

// The list's rows: the badge, the text on one line, who put it, its state; no lines between rows.
enum Role { NumberRole = Qt::UserRole, TextRole, AuthorRole, DoneRole, KindRole };
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return {o.rect.width(), 36}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const Look l = lookOf(o.widget ? o.widget : qobject_cast<QWidget*>(parent()));
        const dn::Callout c = badgeOf(i.data(NumberRole).toInt(), dn::CalloutKind(i.data(KindRole).toInt()), i.data(DoneRole).toBool());
        const bool dark = calloutDarkTheme();
        const QColor col = calloutColor(c.kind, c.done, dark);
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(o.rect).adjusted(2, 1, -2, -1);
        if (o.state & QStyle::State_Selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(withAlpha(col, l.dark ? 58 : 30));
            p->drawRoundedRect(r, 7, 7);
        } else if (o.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(l.fill);
            p->drawRoundedRect(r, 7, 7);
        }
        QFont f = o.font;
        f.setPixelSize(12);
        p->setFont(f);
        drawCalloutBadge(*p, QPointF(r.left() + 16, r.center().y()), 9, c, dark, false);
        // Right: who put it (AI in the ask colour) and its state.
        QFont small = f;
        small.setPixelSize(10);
        small.setBold(true);
        const QFontMetricsF sm(small);
        const QString status = c.done ? qtrAs("callout state", "done") : qtrAs("callout state", "open");
        const bool ai = i.data(AuthorRole).toString() == u"ai";
        const QString who = ai ? QStringLiteral("AI") : qtr("you");
        double right = r.right() - 8;
        p->setFont(small);
        const double sw = sm.horizontalAdvance(status);
        p->setPen(c.done ? l.faint : l.soft);
        p->drawText(QRectF(right - sw, r.top(), sw, r.height()), Qt::AlignVCenter | Qt::AlignRight, status);
        right -= sw + 8;
        const double ww = sm.horizontalAdvance(who) + 10;
        const QRectF tag(right - ww, r.center().y() - 8, ww, 16);
        const QColor tagColor = ai ? calloutColor(dn::CalloutKind::Ask, false, dark) : l.soft;
        p->setPen(Qt::NoPen);
        p->setBrush(withAlpha(tagColor, l.dark ? 60 : 32));
        p->drawRoundedRect(tag, 8, 8);
        p->setPen(tagColor);
        p->drawText(tag, Qt::AlignCenter, who);
        right = tag.left() - 8;
        // The text, one line.
        p->setFont(f);
        const QString text = i.data(TextRole).toString().simplified();
        const double left = r.left() + 34;
        const QFontMetricsF fm(f);
        if (text.isEmpty()) {
            QFont it = f;
            it.setItalic(true);
            p->setFont(it);
            p->setPen(l.faint);
            p->drawText(QRectF(left, r.top(), right - left, r.height()), Qt::AlignVCenter | Qt::AlignLeft, qtr("(no text)"));
        } else {
            p->setPen(c.done ? l.soft : l.ink);
            p->drawText(QRectF(left, r.top(), right - left, r.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, right - left));
        }
        p->restore();
    }
};

// The words of a callout's step (the command's prompt) in the interface's language.
QString objectWords(const dn::Document& doc, std::uint64_t id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return qtr("an object no longer there");
    if (!o->name.empty()) return QString::fromStdString(o->name);
    return qtr("object %1", qulonglong(id));
}

}  // namespace

// ---------------------------------------------------------------- building

CalloutsPanel::CalloutsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("calloutsPanel"));
    build();
    restyle();
}

void CalloutsPanel::build()
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("calloutsPage"));
    scroll->setWidget(page);
    auto* box = new QVBoxLayout(page);
    box->setContentsMargins(8, 10, 8, 10);
    box->setSpacing(10);

    // ---- title, counts, New
    {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        auto* title = new QLabel(qtr("Callouts"), page);
        QFont f = title->font();
        f.setPixelSize(14);
        f.setBold(true);
        title->setFont(f);
        row->addWidget(title);
        m_count = new QLabel(page);
        m_count->setObjectName(QStringLiteral("calloutsCount"));
        m_count->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->addWidget(m_count, 1);
        m_newButton = flatButton(qtr("New"), "calloutsNew", page);
        m_newButton->setToolTip(qtr("Callout: put a numbered note in the scene"));
        connect(m_newButton, &QPushButton::clicked, this, [this] {
            if (m_hooks.startNew) m_hooks.startNew();
        });
        row->addWidget(m_newButton);
        box->addLayout(row);
    }

    // ---- New
    m_new = new Card(page);
    m_new->setObjectName(QStringLiteral("calloutsNewPart"));
    {
        auto* v = new QVBoxLayout(m_new);
        v->setContentsMargins(10, 10, 10, 12);
        v->setSpacing(7);
        m_headings.push_back(heading(qtr("New callout"), m_new));
        v->addWidget(m_headings.back());
        m_kindRow = new QWidget(m_new);
        auto* kr = new QHBoxLayout(m_kindRow);
        kr->setContentsMargins(0, 0, 0, 0);
        kr->setSpacing(6);
        for (dn::CalloutKind k : {dn::CalloutKind::Change, dn::CalloutKind::Keep, dn::CalloutKind::Ask}) {
            auto* c = new Chip(kindWords(k), m_kindRow);
            c->setObjectName(QStringLiteral("calloutsKind_%1").arg(QString::fromLatin1(dn::calloutKindName(k))));
            c->setAutoExclusive(true);
            c->setProperty("kind", int(k));
            kr->addWidget(c);
            connect(c, &QAbstractButton::clicked, this, [this, k] {
                if (!m_filling && m_hooks.option) m_hooks.option(QStringLiteral("Kind=%1").arg(QString::fromLatin1(kindOption(k))));
            });
        }
        kr->addStretch(1);
        v->addWidget(m_kindRow);

        auto* scopeHead = new QHBoxLayout;
        m_headings.push_back(heading(qtr("Scope"), m_new));
        scopeHead->addWidget(m_headings.back());
        m_scopeName = new QLabel(m_new);
        m_scopeName->setObjectName(QStringLiteral("calloutsScopeName"));
        scopeHead->addWidget(m_scopeName, 1);
        v->addLayout(scopeHead);
        m_scopeRow = new QWidget(m_new);
        auto* sr = new QHBoxLayout(m_scopeRow);
        sr->setContentsMargins(0, 0, 0, 0);
        sr->setSpacing(2);
        for (int i = 0; i < 8; ++i) {
            const QString s = QString::fromLatin1(kScopes[i]);
            if (i == 4) sr->addSpacing(8);  // parts | regions
            auto* c = new Chip(scopeWords(s), m_scopeRow);
            c->icon = scopeIcon(s);
            c->setAutoExclusive(true);
            c->setObjectName(QStringLiteral("calloutsScope_%1").arg(s));
            c->setToolTip(scopeWords(s) + QStringLiteral(": ") + scopeTip(s));
            sr->addWidget(c);
            connect(c, &QAbstractButton::clicked, this, [this, s] {
                if (!m_filling && m_hooks.option) m_hooks.option(QStringLiteral("Scope=%1").arg(s));
            });
        }
        sr->addStretch(1);
        v->addWidget(m_scopeRow);

        // The cage's points and degree.
        m_cageRow = new QWidget(m_new);
        auto* cv = new QVBoxLayout(m_cageRow);
        cv->setContentsMargins(0, 2, 0, 0);
        cv->setSpacing(6);
        auto* cr = new QHBoxLayout;
        cr->setSpacing(4);
        cv->addLayout(cr);
        auto* pl = new QLabel(qtr("Points"), m_cageRow);
        pl->setToolTip(qtr("Control points along each direction (2 to 6)"));
        pl->setFixedWidth(64);
        cr->addWidget(pl);
        for (int d = 0; d < 3; ++d) {
            m_points[d] = new QSpinBox(m_cageRow);
            m_points[d]->setObjectName(QStringLiteral("calloutsPoints%1").arg(QChar(u'X' + d)));
            m_points[d]->setRange(2, 6);
            m_points[d]->setFixedWidth(48);
            m_points[d]->setToolTip(QStringLiteral("%1").arg(QChar(u'x' + d)));
            cr->addWidget(m_points[d]);
            if (d < 2) cr->addWidget(new QLabel(QStringLiteral("×"), m_cageRow));
            connect(m_points[d], &QSpinBox::valueChanged, this, [this] {
                if (m_filling || !m_hooks.option) return;
                m_hooks.option(QStringLiteral("Points=%1,%2,%3").arg(m_points[0]->value()).arg(m_points[1]->value()).arg(m_points[2]->value()));
            });
        }
        cr->addStretch(1);
        cr = new QHBoxLayout;
        cr->setSpacing(4);
        cv->addLayout(cr);
        auto* dl = new QLabel(qtr("Degree"), m_cageRow);
        dl->setFixedWidth(64);
        cr->addWidget(dl);
        for (int deg : {1, 3}) {
            auto* c = new Chip(QString::number(deg), m_cageRow);
            c->setObjectName(QStringLiteral("calloutsDegree%1").arg(deg));
            c->setAutoExclusive(true);
            c->setToolTip(deg == 1 ? qtr("Flat sides between the points") : qtr("Smooth between the points"));
            cr->addWidget(c);
            connect(c, &QAbstractButton::clicked, this, [this, deg] {
                if (!m_filling && m_hooks.option) m_hooks.option(QStringLiteral("Degree=%1").arg(deg));
            });
        }
        cr->addStretch(1);
        v->addWidget(m_cageRow);

        // On the construction plane or the clicked face's plane (Box, Prism).
        m_alignRow = new QWidget(m_new);
        auto* ar = new QHBoxLayout(m_alignRow);
        ar->setContentsMargins(0, 0, 0, 0);
        ar->setSpacing(4);
        auto* al = new QLabel(qtr("Align"), m_alignRow);
        al->setFixedWidth(64);
        ar->addWidget(al);
        for (const auto& [value, words] : {std::pair{"CPlane", qtr("CPlane")}, std::pair{"Face", qtr("Face plane")}}) {
            auto* c = new Chip(words, m_alignRow);
            c->setObjectName(QStringLiteral("calloutsAlign%1").arg(QString::fromLatin1(value)));
            c->setAutoExclusive(true);
            ar->addWidget(c);
            const QString opt = QStringLiteral("Align=%1").arg(QString::fromLatin1(value));
            connect(c, &QAbstractButton::clicked, this, [this, opt] {
                if (!m_filling && m_hooks.option) m_hooks.option(opt);
            });
        }
        ar->addStretch(1);
        v->addWidget(m_alignRow);

        m_hint = new QLabel(m_new);
        m_hint->setObjectName(QStringLiteral("calloutsHint"));
        m_hint->setWordWrap(true);
        v->addWidget(m_hint);

        m_draft = new QPlainTextEdit(m_new);
        m_draft->setObjectName(QStringLiteral("calloutsText"));
        m_draft->setPlaceholderText(qtr("What to change, keep or ask"));
        m_draft->setFixedHeight(64);
        m_draft->setTabChangesFocus(true);
        m_draft->installEventFilter(this);
        connect(m_draft, &QPlainTextEdit::textChanged, this, [this] {
            if (!m_filling && m_hooks.draftEdited) m_hooks.draftEdited(m_draft->toPlainText());
        });
        v->addWidget(m_draft);

        auto* br = new QHBoxLayout;
        br->setSpacing(6);
        br->addStretch(1);
        m_cancel = flatButton(qtr("Cancel"), "calloutsCancel", m_new);
        connect(m_cancel, &QPushButton::clicked, this, [this] {
            if (m_hooks.cancel) m_hooks.cancel();
        });
        br->addWidget(m_cancel);
        m_done = flatButton(qtr("Done"), "calloutsDone", m_new);
        m_done->setToolTip(qtr("Put the callout with this text (Cmd+Enter)"));
        connect(m_done, &QPushButton::clicked, this, [this] {
            if (m_hooks.finish && m_cmd.canFinish) m_hooks.finish(m_draft->toPlainText().trimmed());
        });
        br->addWidget(m_done);
        v->addLayout(br);
    }
    box->addWidget(m_new);

    // ---- the selected callout
    m_sel = new Card(page);
    m_sel->setObjectName(QStringLiteral("calloutsSelectedPart"));
    {
        auto* v = new QVBoxLayout(m_sel);
        v->setContentsMargins(10, 10, 10, 12);
        v->setSpacing(7);
        auto* head = new QHBoxLayout;
        head->setSpacing(8);
        auto* badge = new Badge(m_sel);
        badge->setObjectName(QStringLiteral("calloutsSelBadge"));
        m_selBadge = badge;
        head->addWidget(badge);
        auto* names = new QVBoxLayout;
        names->setSpacing(0);
        m_selTitle = new QLabel(m_sel);
        m_selTitle->setObjectName(QStringLiteral("calloutsSelTitle"));
        QFont tf = m_selTitle->font();
        tf.setBold(true);
        tf.setPixelSize(13);
        m_selTitle->setFont(tf);
        m_selTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        names->addWidget(m_selTitle);
        m_selAuthor = new QLabel(m_sel);
        names->addWidget(m_selAuthor);
        head->addLayout(names, 1);
        auto* done = new Chip(qtrAs("callout state", "Done"), m_sel);
        done->setObjectName(QStringLiteral("calloutsSelDone"));
        done->setToolTip(qtr("Mark it done, or open again"));
        done->dot = calloutColor(dn::CalloutKind::Change, true, false);
        head->addWidget(done);
        connect(done, &QAbstractButton::clicked, this, [this](bool on) {
            if (!m_filling && m_hooks.change && m_selected) m_hooks.change(m_selected, "Callout done", [on](dn::Callout& c) { c.done = on; });
        });
        v->addLayout(head);

        m_selText = new QPlainTextEdit(m_sel);
        m_selText->setObjectName(QStringLiteral("calloutsSelText"));
        m_selText->setPlaceholderText(qtr("What to change, keep or ask"));
        m_selText->setFixedHeight(58);
        m_selText->setTabChangesFocus(true);
        m_selText->installEventFilter(this);
        v->addWidget(m_selText);

        m_selKindRow = new QWidget(m_sel);
        auto* kr = new QHBoxLayout(m_selKindRow);
        kr->setContentsMargins(0, 0, 0, 0);
        kr->setSpacing(6);
        for (dn::CalloutKind k : {dn::CalloutKind::Change, dn::CalloutKind::Keep, dn::CalloutKind::Ask}) {
            auto* c = new Chip(kindWords(k), m_selKindRow);
            c->setObjectName(QStringLiteral("calloutsSelKind_%1").arg(QString::fromLatin1(dn::calloutKindName(k))));
            c->setAutoExclusive(true);
            c->setProperty("kind", int(k));
            kr->addWidget(c);
            connect(c, &QAbstractButton::clicked, this, [this, k] {
                if (!m_filling && m_hooks.change && m_selected) m_hooks.change(m_selected, "Callout kind", [k](dn::Callout& x) { x.kind = k; });
            });
        }
        kr->addStretch(1);
        v->addWidget(m_selKindRow);

        m_selScope = new QLabel(m_sel);
        m_selScope->setObjectName(QStringLiteral("calloutsSelScope"));
        m_selScope->setWordWrap(true);
        v->addWidget(m_selScope);
        auto* rb = new QGridLayout;  // two buttons a row: the panel is narrow
        rb->setHorizontalSpacing(6);
        rb->setVerticalSpacing(6);
        m_regionGrid = rb;
        m_editRegion = flatButton(qtr("Edit Region"), "calloutsEditRegion", m_sel);
        m_editRegion->setToolTip(qtr("Show the region's points in the view to drag them"));
        m_toPoints = flatButton(qtr("Convert to Points"), "calloutsToPoints", m_sel);
        m_toPoints->setToolTip(qtr("The sphere becomes about 26 points to pull freely"));
        m_selectScope = flatButton(qtr("Select Scope"), "calloutsSelectScope", m_sel);
        m_selectScope->setToolTip(qtr("Select the faces, edges or objects it is about"));
        m_bubbleBack = flatButton(qtr("Bubble Back"), "calloutsBubbleBack", m_sel);
        m_bubbleBack->setToolTip(qtr("Bubble Back in Place"));
        for (QPushButton* b : {m_editRegion, m_toPoints, m_selectScope, m_bubbleBack}) b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        v->addLayout(rb);
        connect(m_editRegion, &QPushButton::clicked, this, [this] {
            if (m_hooks.editRegion && m_selected) m_hooks.editRegion(m_selected);
        });
        connect(m_toPoints, &QPushButton::clicked, this, [this] {
            if (m_hooks.toPoints && m_selected) m_hooks.toPoints(m_selected);
        });
        connect(m_selectScope, &QPushButton::clicked, this, [this] {
            if (m_hooks.selectScope && m_selected) m_hooks.selectScope(m_selected);
        });
        connect(m_bubbleBack, &QPushButton::clicked, this, [this] {
            if (m_hooks.bubbleBack && m_selected) m_hooks.bubbleBack(m_selected);
        });

        m_headings.push_back(heading(qtr("Conversation"), m_sel));
        v->addWidget(m_headings.back());
        m_talk = new QWidget(m_sel);
        m_talk->setObjectName(QStringLiteral("calloutsTalk"));
        m_talkBox = new QVBoxLayout(m_talk);
        m_talkBox->setContentsMargins(0, 0, 0, 0);
        m_talkBox->setSpacing(6);
        v->addWidget(m_talk);
        auto* rr = new QHBoxLayout;
        rr->setSpacing(6);
        m_reply = new QLineEdit(m_sel);
        m_reply->setObjectName(QStringLiteral("calloutsReply"));
        m_reply->setPlaceholderText(qtr("Reply"));
        rr->addWidget(m_reply, 1);
        m_replySend = flatButton(qtr("Send"), "calloutsReplySend", m_sel);
        rr->addWidget(m_replySend);
        v->addLayout(rr);
        auto send = [this] {
            const QString t = m_reply->text().trimmed();
            if (t.isEmpty() || !m_selected || !m_hooks.reply) return;
            m_reply->clear();
            m_hooks.reply(m_selected, t);
        };
        connect(m_reply, &QLineEdit::returnPressed, this, send);
        connect(m_replySend, &QPushButton::clicked, this, send);

        auto* db = new QHBoxLayout;
        db->addStretch(1);
        m_delete = flatButton(qtr("Delete Callout"), "calloutsDelete", m_sel);
        connect(m_delete, &QPushButton::clicked, this, [this] {
            if (m_hooks.remove && m_selected) m_hooks.remove(m_selected);
        });
        db->addWidget(m_delete);
        v->addLayout(db);
    }
    box->addWidget(m_sel);

    // ---- the list
    {
        auto* head = new QHBoxLayout;
        m_headings.push_back(heading(qtr("All callouts"), page));
        head->addWidget(m_headings.back());
        head->addStretch(1);
        box->addLayout(head);
        m_filterRow = new QWidget(page);
        auto* fr = new QHBoxLayout(m_filterRow);
        fr->setContentsMargins(0, 0, 0, 0);
        fr->setSpacing(4);
        const std::pair<const char*, QString> statuses[] = {{"All", qtr("All")}, {"Open", qtrAs("callout state", "Open")}, {"Done", qtrAs("callout state", "Done")}};
        for (int i = 0; i < 3; ++i) {
            auto* c = new Chip(statuses[i].second, m_filterRow);
            c->setObjectName(QStringLiteral("calloutsFilter%1").arg(QString::fromLatin1(statuses[i].first)));
            c->setAutoExclusive(true);
            c->setChecked(i == 0);
            fr->addWidget(c);
            connect(c, &QAbstractButton::clicked, this, [this, i] {
                m_status = i;
                m_listVersion = 0;
                fillList();
            });
        }
        fr->addSpacing(8);
        int bit = 1;
        for (dn::CalloutKind k : {dn::CalloutKind::Change, dn::CalloutKind::Keep, dn::CalloutKind::Ask}) {
            auto* c = new Chip(QString(), m_filterRow);
            c->setObjectName(QStringLiteral("calloutsFilterKind_%1").arg(QString::fromLatin1(dn::calloutKindName(k))));
            c->setToolTip(qtr("Show %1 callouts", kindWords(k)));
            c->setChecked(true);
            c->setProperty("kind", int(k));
            c->setFixedSize(26, 26);
            c->icon = [](QPainter& p, const QRectF& r, const QColor&, const QColor& acc) {
                p.setPen(Qt::NoPen);
                p.setBrush(acc);
                p.drawEllipse(r.center(), 4.5, 4.5);
            };
            fr->addWidget(c);
            connect(c, &QAbstractButton::toggled, this, [this, bit](bool on) {
                m_kinds = on ? (m_kinds | bit) : (m_kinds & ~bit);
                m_listVersion = 0;
                fillList();
            });
            bit <<= 1;
        }
        fr->addStretch(1);
        box->addWidget(m_filterRow);

        m_list = new QListWidget(page);
        m_list->setObjectName(QStringLiteral("calloutsList"));
        m_list->setFrameShape(QFrame::NoFrame);
        m_list->setItemDelegate(new RowDelegate(m_list));
        m_list->setMouseTracking(true);
        m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setFocusPolicy(Qt::NoFocus);
        m_list->setUniformItemSizes(true);
        box->addWidget(m_list);
        connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
            const int n = it->data(NumberRole).toInt();
            if (m_hooks.select) m_hooks.select(n, true);
        });
        connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
            const int n = it->data(NumberRole).toInt();
            if (m_hooks.select) m_hooks.select(n, false);
            if (m_selected == n && m_selText->isVisible()) {
                m_selText->setFocus();
                m_selText->selectAll();
            }
        });
        m_empty = new QLabel(page);
        m_empty->setObjectName(QStringLiteral("calloutsEmpty"));
        m_empty->setWordWrap(true);
        m_empty->setAlignment(Qt::AlignCenter);
        box->addWidget(m_empty);

        // The user, 2026-11-25 ("callout如何推给AI？"): an AI client only reads callouts when asked; this copies the asking.
        m_sendAi = flatButton(qtr("Send the Open Callouts to the AI"), "calloutsSendAi", page);
        m_sendAi->setToolTip(qtr("Copies a request for your AI client (Claude) to read the open callouts and work on them; paste it into the chat"));
        m_sendNote = new QLabel(page);
        m_sendNote->setObjectName(QStringLiteral("calloutsSendNote"));
        m_sendNote->setWordWrap(true);
        m_sendNote->hide();
        connect(m_sendAi, &QPushButton::clicked, this, [this] {
            if (!m_hooks.sendToAi) return;
            m_sendNote->setText(m_hooks.sendToAi());
            m_sendNote->show();
        });
        box->addWidget(m_sendAi);
        box->addWidget(m_sendNote);

        auto* foot = new QHBoxLayout;
        foot->setSpacing(6);
        m_showToggle = flatButton(qtr("Hide Callouts"), "calloutsShowToggle", page);
        m_showToggle->setToolTip(qtr("Callouts shown in the viewports, or hidden"));
        connect(m_showToggle, &QPushButton::clicked, this, [this] {
            if (m_hooks.setShown) m_hooks.setShown(!m_shown);
        });
        foot->addWidget(m_showToggle);
        foot->addStretch(1);
        m_deleteDone = flatButton(qtr("Delete Done"), "calloutsDeleteDone", page);
        m_deleteDone->setToolTip(qtr("Delete Done Callouts"));
        connect(m_deleteDone, &QPushButton::clicked, this, [this] {
            if (m_hooks.deleteDone) m_hooks.deleteDone();
        });
        foot->addWidget(m_deleteDone);
        box->addLayout(foot);
    }
    box->addStretch(1);
    m_new->hide();
    m_sel->hide();
}

void CalloutsPanel::restyle()
{
    const Look l = lookOf(this);
    const QColor change = calloutColor(dn::CalloutKind::Change, false, calloutDarkTheme());
    // Buttons: quiet, rounded, no frame lines but a faint one; Done in the command's kind colour.
    const QString button = QStringLiteral(
                               "QPushButton { border: 1px solid %1; border-radius: 6px; padding: 3px 10px; background: transparent; color: %2; font-size: 12px; }"
                               "QPushButton:hover { background: %3; }"
                               "QPushButton:disabled { color: %4; border-color: %3; }")
                               .arg(l.line.name(QColor::HexArgb), l.ink.name(), l.fill.name(QColor::HexArgb), l.faint.name());
    for (QPushButton* b : findChildren<QPushButton*>()) b->setStyleSheet(button);
    const QColor acc = calloutColor(m_cmd.kind, false, calloutDarkTheme());
    m_done->setStyleSheet(QStringLiteral("QPushButton { border: none; border-radius: 6px; padding: 4px 14px; background: %1; color: white; font-size: 12px; font-weight: 600; }"
                                         "QPushButton:hover { background: %2; }"
                                         "QPushButton:disabled { background: %3; color: %4; }")
                              .arg(acc.name(), acc.darker(112).name(), l.fill.name(QColor::HexArgb), l.faint.name()));
    m_delete->setStyleSheet(QStringLiteral("QPushButton { border: none; padding: 3px 4px; background: transparent; color: %1; font-size: 12px; }"
                                           "QPushButton:hover { text-decoration: underline; }")
                                .arg((l.dark ? QColor(0xFF, 0x7A, 0x7A) : QColor(0xD6, 0x45, 0x45)).name()));
    m_newButton->setStyleSheet(QStringLiteral("QPushButton { border: none; border-radius: 6px; padding: 4px 12px; background: %1; color: white; font-size: 12px; font-weight: 600; }"
                                              "QPushButton:hover { background: %2; }")
                                   .arg(change.name(), change.darker(112).name()));
    const QString field = QStringLiteral("QPlainTextEdit, QLineEdit { border: 1px solid %1; border-radius: 6px; padding: 4px 6px; background: %2; color: %3; font-size: 12px; }"
                                         "QPlainTextEdit:focus, QLineEdit:focus { border-color: %4; }")
                              .arg(l.line.name(QColor::HexArgb), l.base.name(), l.ink.name(), mix(acc, l.base, 0.15).name());
    for (QWidget* w : {static_cast<QWidget*>(m_draft), static_cast<QWidget*>(m_selText), static_cast<QWidget*>(m_reply)}) w->setStyleSheet(field);
    for (QWidget* h : m_headings) h->setStyleSheet(QStringLiteral("color: %1;").arg(l.soft.name()));
    m_count->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(l.soft.name()));
    m_scopeName->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(l.soft.name()));
    m_selAuthor->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(l.soft.name()));
    m_selScope->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(l.ink.name()));
    m_hint->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: 6px; padding: 6px 9px; border-left: 3px solid %3; font-size: 12px; }")
                              .arg(withAlpha(acc, l.dark ? 40 : 22).name(QColor::HexArgb), l.ink.name(), acc.name()));
    m_empty->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; padding: 14px 6px;").arg(l.soft.name()));
    m_list->setStyleSheet(QStringLiteral("QListWidget { background: transparent; border: none; outline: none; }"));
    for (QLabel* lab : m_cageRow->findChildren<QLabel*>()) lab->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(l.soft.name()));
    for (QLabel* lab : m_alignRow->findChildren<QLabel*>()) lab->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(l.soft.name()));
    // Kind chips: their dot and checked colour are the kind's.
    for (Chip* c : chipsIn(this)) {
        const QVariant k = c->property("kind");
        if (k.isValid()) {
            const QColor kc = calloutColor(dn::CalloutKind(k.toInt()), false, calloutDarkTheme());
            c->accent = kc;
            if (!c->icon) c->dot = kc;
        } else if (c->icon) {
            c->accent = acc;
        } else {
            c->accent = l.ink;
        }
        c->update();
    }
    if (auto* done = chipNamed(this, QStringLiteral("calloutsSelDone"))) {
        done->dot = calloutColor(dn::CalloutKind::Change, true, calloutDarkTheme());
        done->accent = done->dot;
    }
}

void CalloutsPanel::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) {
        static bool busy = false;  // setting style sheets sends these again
        if (busy) return;
        busy = true;
        restyle();
        busy = false;
    }
}

void CalloutsPanel::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (m_dirty) refresh();
}

bool CalloutsPanel::eventFilter(QObject* watched, QEvent* e)
{
    if (watched == m_selText && e->type() == QEvent::FocusOut) commitText();
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter;
        if (enter && (k->modifiers() & Qt::ControlModifier)) {  // Cmd+Enter (Qt's Control on a Mac)
            if (watched == m_draft) m_done->click();
            if (watched == m_selText) commitText(), m_selText->clearFocus();
            return true;
        }
    }
    return QWidget::eventFilter(watched, e);
}

// ---------------------------------------------------------------- filling

void CalloutsPanel::setCommand(const Command& c)
{
    const bool kindChanged = c.kind != m_cmd.kind;
    if (c == m_cmd) return;
    const bool started = c.running && !m_cmd.running;
    m_cmd = c;
    if (started) {
        m_filling = true;
        m_draft->clear();
        m_filling = false;
    }
    if (kindChanged) restyle();
    fillNew();
    fillSelected();
}

void CalloutsPanel::setSelected(int number)
{
    if (number == m_selected) return;
    commitText();
    m_selected = number;
    m_selFor = -1;
    fillSelected();
    m_filling = true;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(NumberRole).toInt() == number) m_list->setCurrentRow(i);
    if (!number || !m_doc.callouts().find(number)) m_list->clearSelection();
    m_filling = false;
}

void CalloutsPanel::setShown(bool on)
{
    m_shown = on;
    m_showToggle->setText(on ? qtr("Hide Callouts") : qtr("Show Callouts"));
}

void CalloutsPanel::setDraft(const QString& text)
{
    if (m_draft->toPlainText() == text) return;
    m_filling = true;
    m_draft->setPlainText(text);
    m_draft->moveCursor(QTextCursor::End);
    m_filling = false;
}

QString CalloutsPanel::draft() const { return m_draft->toPlainText(); }
bool CalloutsPanel::draftFocused() const { return m_draft->hasFocus(); }
void CalloutsPanel::setReplyText(const QString& text) { m_reply->setText(text); }
void CalloutsPanel::setSelectedText(const QString& text)
{
    m_selText->setPlainText(text);
    commitText();
}

void CalloutsPanel::setFilter(int status, int kinds)
{
    m_status = std::clamp(status, 0, 2);
    m_kinds = kinds & 7;
    m_filling = true;
    const char* names[] = {"All", "Open", "Done"};
    if (auto* c = chipNamed(this, QStringLiteral("calloutsFilter%1").arg(QString::fromLatin1(names[m_status])))) c->setChecked(true);
    int bit = 1;
    for (const char* k : {"change", "keep", "ask"}) {
        if (auto* c = chipNamed(this, QStringLiteral("calloutsFilterKind_%1").arg(QString::fromLatin1(k)))) c->setChecked(m_kinds & bit);
        bit <<= 1;
    }
    m_kinds = kinds & 7;
    m_status = std::clamp(status, 0, 2);
    m_filling = false;
    m_listVersion = 0;
    fillList();
}

void CalloutsPanel::refresh()
{
    if (!isVisible()) {
        m_dirty = true;
        return;
    }
    m_dirty = false;
    fillNew();
    fillSelected();
    fillList();
}

void CalloutsPanel::fillNew()
{
    m_new->setVisible(m_cmd.running);
    m_newButton->setVisible(!m_cmd.running);
    if (!m_cmd.running) return;
    m_filling = true;
    for (Chip* c : chipsIn(m_kindRow)) c->setChecked(dn::CalloutKind(c->property("kind").toInt()) == m_cmd.kind);
    for (Chip* c : chipsIn(m_scopeRow)) {
        const QString s = c->objectName().section(u'_', 1);
        c->setChecked(s == m_cmd.scope);
        c->setEnabled(m_cmd.scopeOpen || s == m_cmd.scope);
    }
    m_scopeName->setText(scopeWords(m_cmd.scope));
    const bool box = m_cmd.scope == u"Box";
    m_cageRow->setVisible(box && m_cmd.scopeOpen);
    m_alignRow->setVisible((box || m_cmd.scope == u"Prism") && m_cmd.scopeOpen);
    for (int d = 0; d < 3; ++d) m_points[d]->setValue(m_cmd.points[d]);
    if (auto* c = chipNamed(this, QStringLiteral("calloutsDegree%1").arg(m_cmd.degree))) c->setChecked(true);
    if (auto* c = chipNamed(this, m_cmd.alignFace ? QStringLiteral("calloutsAlignFace") : QStringLiteral("calloutsAlignCPlane"))) c->setChecked(true);
    m_hint->setText(m_cmd.hint);
    m_done->setEnabled(m_cmd.canFinish);
    m_filling = false;
}

QString CalloutsPanel::scopeSummary(const dn::Callout& c) const
{
    QString s;
    switch (c.scope) {
    case dn::CalloutScope::Faces:
    case dn::CalloutScope::Edges:
    case dn::CalloutScope::Vertices: {
        const dn::ResolvedScope r = dn::resolveScope(m_doc, c);
        const int n = int(c.parts.size());
        if (c.scope == dn::CalloutScope::Faces) s = n == 1 ? qtr("1 face") : qtr("%1 faces", n);
        else if (c.scope == dn::CalloutScope::Edges) s = n == 1 ? qtr("1 edge") : qtr("%1 edges", n);
        else s = n == 1 ? qtr("1 corner") : qtr("%1 corners", n);
        s += QStringLiteral(" · ") + objectWords(m_doc, c.object);
        // Card CALL-SUBD: a SubD's parts by their lasting names (face@12 ...), as the AI reads them.
        if (!r.names.empty()) {
            QStringList names;
            for (size_t i = 0; i < r.names.size() && i < 4; ++i) names << QString::fromStdString(r.names[i]);
            s += QStringLiteral(" · ") + names.join(QStringLiteral(", ")) + (r.names.size() > 4 ? QStringLiteral(" …") : QString());
        }
        if (!r.missing.empty()) s += QStringLiteral(" · ") + qtr("%1 no longer there", int(r.missing.size()));
        break;
    }
    case dn::CalloutScope::Object: s = qtr("Whole object") + QStringLiteral(" · ") + objectWords(m_doc, c.object); break;
    case dn::CalloutScope::Region: {
        const dn::CalloutRegion& r = c.region;
        if (r.shape == dn::CalloutRegion::Shape::Sphere) s = qtr("Sphere, radius %1", QString::fromStdString(dn::lengthText(m_doc, r.radius)));
        else if (r.shape == dn::CalloutRegion::Shape::Cage) s = qtr("Cage %1×%2×%3", r.cageCount[0], r.cageCount[1], r.cageCount[2]);
        else s = qtr("Region of %1 points", int(r.poly.points.size()));
        const int inside = int(dn::regionContents(m_doc, r).size());
        s += QStringLiteral(" · ") + (inside == 0 ? qtr("nothing inside") : inside == 1 ? qtr("1 object inside") : qtr("%1 objects inside", inside));
        if (r.shape == dn::CalloutRegion::Shape::Polyhedron && dn::polyhedronFolded(r.poly)) s += QStringLiteral(" · ") + qtr("folds through itself");
        break;
    }
    case dn::CalloutScope::None: s = qtr("A point only"); break;
    }
    return s;
}

void CalloutsPanel::fillSelected()
{
    const dn::Callout* c = m_selected ? m_doc.callouts().find(m_selected) : nullptr;
    m_sel->setVisible(c && !m_cmd.running);
    if (!c || m_cmd.running) return;
    // Filled again when the callouts changed, or (its scope in words) the objects.
    if (m_selFor == m_selected && m_selVersion == m_doc.calloutsVersion() && m_selChanges == m_doc.changeCount()) return;
    m_selFor = m_selected;
    m_selVersion = m_doc.calloutsVersion();
    m_selChanges = m_doc.changeCount();
    m_filling = true;
    auto* badge = static_cast<Badge*>(m_selBadge);
    badge->c = *c;
    badge->shown = true;
    badge->update();
    m_selTitle->setText(qtr("Callout %1", c->number) + QStringLiteral("  ·  ") + kindWords(c->kind));
    m_selAuthor->setText(c->author == "ai" ? qtr("Put by AI") : qtr("Put by you"));
    if (!m_selText->hasFocus()) m_selText->setPlainText(QString::fromStdString(c->text));
    for (Chip* k : chipsIn(m_selKindRow)) k->setChecked(dn::CalloutKind(k->property("kind").toInt()) == c->kind);
    if (auto* d = chipNamed(this, QStringLiteral("calloutsSelDone"))) d->setChecked(c->done);
    m_selScope->setText(scopeSummary(*c));
    const bool region = c->scope == dn::CalloutScope::Region;
    m_editRegion->setVisible(region);
    m_toPoints->setVisible(region && c->region.shape == dn::CalloutRegion::Shape::Sphere);
    m_bubbleBack->setVisible(c->bubbleDx != 0 || c->bubbleDy != 0);
    m_selectScope->setVisible(c->scope != dn::CalloutScope::None);
    {  // the shown ones two a row
        int k = 0;
        for (QPushButton* b : {m_editRegion, m_toPoints, m_selectScope, m_bubbleBack}) {
            m_regionGrid->removeWidget(b);
            if (!b->isVisibleTo(m_sel)) continue;
            m_regionGrid->addWidget(b, k / 2, k % 2);
            ++k;
        }
    }

    // The conversation: its text by whoever put it, then the replies in order.
    while (QLayoutItem* it = m_talkBox->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    const Look l = lookOf(this);
    const bool dark = calloutDarkTheme();
    auto line = [&](const std::string& author, const std::string& text, bool first) {
        auto* row = new QWidget(m_talk);
        row->setObjectName(QStringLiteral("calloutsTalkLine"));
        row->setProperty("author", QString::fromStdString(author));
        row->setProperty("text", QString::fromStdString(text));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        const bool ai = author == "ai";
        auto* tag = new QLabel(ai ? QStringLiteral("AI") : qtr("you"), row);
        const QColor tc = ai ? calloutColor(dn::CalloutKind::Ask, false, dark) : l.soft;
        tag->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: 8px; padding: 1px 7px; font-size: 10px; font-weight: 600; }")
                               .arg(withAlpha(tc, l.dark ? 60 : 32).name(QColor::HexArgb), tc.name()));
        tag->setFixedHeight(16);
        h->addWidget(tag, 0, Qt::AlignTop);
        auto* words = new QLabel(row);
        words->setWordWrap(true);
        words->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (text.empty()) {
            words->setText(qtr("(no text)"));
            words->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-style: italic;").arg(l.faint.name()));
        } else {
            words->setText(QString::fromStdString(text));
            words->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(first ? l.soft.name() : l.ink.name()));
        }
        h->addWidget(words, 1);
        m_talkBox->addWidget(row);
    };
    line(c->author, c->text, true);
    for (const dn::CalloutReply& r : c->replies) line(r.author, r.text, false);
    m_filling = false;
}

void CalloutsPanel::fillList()
{
    const dn::CalloutSet& set = m_doc.callouts();
    const int open = set.openCount(), all = int(set.items.size());
    m_count->setText(all == 0 ? QString() : qtr("%1 open · %2 done", open, all - open));
    m_deleteDone->setEnabled(all > open);
    if (m_listVersion == m_doc.calloutsVersion() && m_list->count() > 0) return;
    m_listVersion = m_doc.calloutsVersion();
    m_filling = true;
    m_list->clear();
    for (const dn::Callout& c : set.items) {
        if ((m_status == 1 && c.done) || (m_status == 2 && !c.done)) continue;
        const int bit = c.kind == dn::CalloutKind::Change ? 1 : c.kind == dn::CalloutKind::Keep ? 2 : 4;
        if (!(m_kinds & bit)) continue;
        auto* it = new QListWidgetItem(m_list);
        it->setData(NumberRole, c.number);
        it->setData(TextRole, QString::fromStdString(c.text));
        it->setData(AuthorRole, QString::fromStdString(c.author));
        it->setData(DoneRole, c.done);
        it->setData(KindRole, int(c.kind));
        it->setToolTip(QString::fromStdString(c.text));
        if (c.number == m_selected) m_list->setCurrentItem(it);
    }
    m_list->setFixedHeight(std::max(1, m_list->count()) * 36 + 4);
    m_list->setVisible(m_list->count() > 0);
    m_filling = false;
    if (all == 0) m_empty->setText(qtr("No callouts yet. Press New (or the Callout button under the views), click a face in a view, then write what to change, keep or ask."));
    else if (m_list->count() == 0) m_empty->setText(qtr("No callout matches these filters."));
    m_empty->setVisible(m_list->count() == 0);
}

void CalloutsPanel::commitText()
{
    if (!m_selected || !m_hooks.change) return;
    const dn::Callout* c = m_doc.callouts().find(m_selected);
    if (!c) return;
    const std::string text = m_selText->toPlainText().trimmed().toStdString();
    if (text == c->text) return;
    m_hooks.change(m_selected, "Callout text", [text](dn::Callout& x) { x.text = text; });
}

// ---------------------------------------------------------------- what shows (tests)

QJsonObject CalloutsPanel::state(const QWidget* in) const
{
    auto rectOf = [in](const QWidget* w) {
        const QPoint at = w->mapTo(in, QPoint(0, 0));
        return QJsonArray{at.x(), at.y(), w->width(), w->height()};
    };
    QJsonObject o{{"visible", isVisible()}, {"new_shown", m_new->isVisible()}, {"selected_shown", m_sel->isVisible()}, {"selected", m_selected},
                  {"hint", m_hint->text()}, {"draft", m_draft->toPlainText()}, {"count", m_count->text()}, {"shown", m_shown},
                  {"cage_options", m_cageRow->isVisible()}, {"align_options", m_alignRow->isVisible()}, {"done_enabled", m_done->isEnabled()},
                  {"empty", m_empty->isVisible() ? m_empty->text() : QString()}};
    for (const Chip* c : chipsIn(m_kindRow))
        if (c->isChecked()) o["kind"] = c->objectName().section(u'_', 1);
    for (const Chip* c : chipsIn(m_scopeRow))
        if (c->isChecked()) o["scope"] = c->objectName().section(u'_', 1);
    if (m_sel->isVisible()) {
        o["sel_title"] = m_selTitle->text();
        o["sel_text"] = m_selText->toPlainText();
        o["sel_scope"] = m_selScope->text();
        for (const Chip* c : chipsIn(m_selKindRow))
            if (c->isChecked()) o["sel_kind"] = c->objectName().section(u'_', 1);
        if (const auto* d = chipNamed(this, QStringLiteral("calloutsSelDone"))) o["sel_done"] = d->isChecked();
        QJsonArray talk;
        for (const QWidget* row : m_talk->findChildren<QWidget*>(QStringLiteral("calloutsTalkLine")))
            talk.append(QJsonObject{{"author", row->property("author").toString()}, {"text", row->property("text").toString()}});
        o["conversation"] = talk;
    }
    QJsonArray rows;
    for (int i = 0; i < m_list->count(); ++i) {
        const QListWidgetItem* it = m_list->item(i);
        const QRect r = m_list->visualItemRect(it);
        const QPoint at = m_list->viewport()->mapTo(in, r.topLeft());
        rows.append(QJsonObject{{"number", it->data(NumberRole).toInt()},
                                {"text", it->data(TextRole).toString()},
                                {"author", it->data(AuthorRole).toString()},
                                {"status", it->data(DoneRole).toBool() ? "done" : "open"},
                                {"kind", QString::fromLatin1(dn::calloutKindName(dn::CalloutKind(it->data(KindRole).toInt())))},
                                {"selected", it->isSelected()},
                                {"rect", QJsonArray{at.x(), at.y(), r.width(), r.height()}}});
    }
    o["list"] = rows;
    QJsonObject rects;
    for (const QWidget* w : findChildren<QWidget*>())
        if (w->objectName().startsWith(u"callouts") && w->isVisible() && w != m_list) rects[w->objectName()] = rectOf(w);
    o["rects"] = rects;
    return o;
}

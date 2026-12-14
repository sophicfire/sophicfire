// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PickModeSwitch.h"

#include <QEvent>
#include <QFontMetrics>
#include <QToolButton>

#include <algorithm>

#include "Language.h"
#include "PlaceholderIcon.h"
#include "core/Command.h"

namespace {

constexpr int kIcon = 16;
constexpr int kGap = 1;   // between named buttons; icons alone stand side by side, so the switch is as narrow as the Face/Edge button was
constexpr int kBoxGap = 4;  // before the Box select mark, which is not one of the four

QFont boldOf(const QWidget* w)
{
    QFont f = w->font();
    f.setBold(true);  // the active one is bold: every width has room for it, so nothing moves when the mode changes
    return f;
}

}  // namespace

PickModeSwitch::PickModeSwitch(Hooks hooks, QWidget* parent) : QWidget(parent), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("pickMode"));
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);  // up to its names' width, down to the icons'
    const QString keys = QLatin1Char('\n') + qtr("Ctrl+Shift click (or Cmd+Shift) picks an edge or a face in any mode.");
    struct Def {
        const char* name;
        const char* icon;
        QString text, tip;
    };
    const Def defs[] = {
        {"pickModeObject", "edit.pick_object", qtrAs("pick mode", "Object"), qtr("Object (key 0): a click picks whole objects.") + keys},
        {"pickModePoint", "edit.pick_point", qtr("Point"),
         qtr("Point (key 1): a click picks a point of a SubD (Shift adds); drag the gumball to move it.\nA solid's points are not picked "
             "directly: SolidPtOn shows the corners of a flat-faced solid to drag.")},
        {"pickModeEdge", "edit.pick_edge", qtr("Edge"),
         qtr("Edge (key 2): a click picks an edge of a SubD or a solid (Shift adds); drag the gumball to move it, the blue arrow "
             "to fillet a solid's edge.") + keys},
        {"pickModeFace", "edit.pick_face", qtr("Face"),
         qtr("Face (key 3): a click picks a face of a SubD or a solid (Shift adds); drag the gumball to push, pull, move or turn it."
             "\nRight click: Boolean=Auto or None, what happens when a solid's face is pushed into another solid.") + keys},
    };
    setStyleSheet(QStringLiteral("QToolButton { border: 1px solid #c4c4c4; border-radius: 3px; padding: 0; margin: 0; background: #f7f7f7; }"
                                 "QToolButton:checked { background: #ffd54a; border-color: #b8860b; font-weight: bold; }"
                                 "QToolButton:pressed { background: #e2e2e2; }"));
    auto make = [&](const char* name, const char* icon, const QString& text, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setObjectName(QLatin1String(name));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);  // the single keys keep working after a click here
        b->setIcon(PlaceholderIcon::forCommand(QLatin1String(icon), text, true));
        b->setIconSize({kIcon, kIcon});
        b->setText(text);
        b->setToolTip(tip);
        return b;
    };
    for (int i = 0; i < 4; ++i) {
        auto* b = make(defs[i].name, defs[i].icon, defs[i].text, defs[i].tip);
        const auto mode = dn::SubDMode(i);
        connect(b, &QToolButton::clicked, this, [this, b, mode] {
            b->setChecked(!b->isChecked());  // the click's own toggle undone: showState() says what is on
            if (m_hooks.choose) m_hooks.choose(mode);
        });
        m_buttons << b;
    }
    auto* face = button(dn::SubDMode::Face);
    face->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(face, &QToolButton::customContextMenuRequested, this, [this, face](const QPoint& at) {
        if (m_hooks.faceMenu) m_hooks.faceMenu(face->mapToGlobal(at));
    });
    m_box = make("pickModeBox", "edit.box_select_mode", qtr("Box select"),
                 qtr("Box select mode is on: a drag always draws a box, also from a control point. Click (or B) to turn it off."));
    m_box->setVisible(false);
    connect(m_box, &QToolButton::clicked, this, [this] {
        m_box->setChecked(true);
        if (m_hooks.boxOff) m_hooks.boxOff();
    });
    showState(dn::SelectAnyKind, false);
}

void PickModeSwitch::showState(unsigned f, bool boxSelect)
{
    // Object while any kind of object can be picked, else each kind of part the filter leaves on: usually one, both
    // Edge and Face when the Selection Filter panel ticks both. Nothing ticked: none is on.
    const bool objects = (f & dn::kObjectKinds) != 0;
    const bool on[] = {objects, !objects && (f & dn::SelectSubDVertices), !objects && (f & dn::SelectSubDEdges),
                       !objects && (f & dn::SelectSubDFaces)};
    for (int i = 0; i < 4; ++i) m_buttons[i]->setChecked(on[i]);
    m_box->setChecked(boxSelect);
    if (m_box->isHidden() == boxSelect) {
        m_box->setVisible(boxSelect);
        updateGeometry();
    }
    arrange();
}

QList<QToolButton*> PickModeSwitch::shownButtons() const
{
    QList<QToolButton*> out = m_buttons;
    if (!m_box->isHidden()) out << m_box;
    return out;
}

bool PickModeSwitch::named(const QToolButton* b, Names names) const
{
    return names == Names::All || (names == Names::Active && b != m_box && b->isChecked());
}

int PickModeSwitch::buttonWidth(const QToolButton* b, bool withName) const
{
    const int icon = kIcon + 4;
    return withName ? icon + 4 + QFontMetrics(boldOf(b)).horizontalAdvance(b->text()) + 4 : icon;
}

int PickModeSwitch::widthWith(Names names) const
{
    int w = 0;
    for (const QToolButton* b : shownButtons()) w += buttonWidth(b, named(b, names)) + (b == m_box ? kBoxGap : w && names != Names::None ? kGap : 0);
    return w;
}

int PickModeSwitch::roomFor(Names names) const
{
    if (names != Names::Active) return widthWith(names);
    int icons = 0, widest = 0;
    for (const QToolButton* b : m_buttons) {
        icons += buttonWidth(b, false) + kGap;
        widest = std::max(widest, buttonWidth(b, true) - buttonWidth(b, false));
    }
    return icons + widest + (m_box->isHidden() ? 0 : kBoxGap + buttonWidth(m_box, false));
}

void PickModeSwitch::setMostNames(Names most)
{
    if (most == m_most) return;
    m_most = most;
    updateGeometry();
}

int PickModeSwitch::rowHeight() const { return std::max(kIcon + 4, QFontMetrics(boldOf(this)).height() + 4); }

void PickModeSwitch::arrange()
{
    m_names = width() >= widthWith(Names::All) ? Names::All : width() >= widthWith(Names::Active) ? Names::Active : Names::None;
    const int h = rowHeight(), y = std::max(0, (height() - h) / 2);
    int x = 0;
    for (QToolButton* b : shownButtons()) {
        const bool name = named(b, m_names);
        x += b == m_box ? kBoxGap : x && m_names != Names::None ? kGap : 0;
        b->setToolButtonStyle(name ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        b->setGeometry(x, y, buttonWidth(b, name), h);
        x += b->width();
    }
}

void PickModeSwitch::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    arrange();
}

void PickModeSwitch::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() != QEvent::FontChange && e->type() != QEvent::StyleChange) return;
    updateGeometry();
    if (m_box) arrange();
}

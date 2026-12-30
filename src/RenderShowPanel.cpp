// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RenderShowPanel.h"

#include <QAbstractItemModel>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Document.h"
#include "core/NamedViews.h"
#include "core/Shadows.h"

namespace {
QString hourText(double h)
{
    const int m = int(std::lround(h * 60));
    return QStringLiteral("%1:%2").arg(m / 60).arg(m % 60, 2, 10, QLatin1Char('0'));
}
}  // namespace

RenderShowPanel::RenderShowPanel(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("renderShowPanel"));
    setMinimumWidth(270);
    setMaximumWidth(360);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(6);
    auto* head = new QLabel(qtr("Presentation"), this);
    QFont f = head->font();
    f.setBold(true);
    head->setFont(f);
    v->addWidget(head);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("renderShowList"));
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setToolTip(qtr("The stops in order: drag to reorder, double-click to look at one in the window"));
    v->addWidget(m_list, 1);
    auto* row = new QHBoxLayout;
    auto pushButton = [&](const char* name, const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, this);
        b->setObjectName(QString::fromLatin1(name));
        b->setToolTip(tip);
        row->addWidget(b);
        return b;
    };
    m_add = pushButton("renderShowAdd", qtr("Add View"), qtr("A stop at the render window's camera now (kept as a named view)"));
    m_remove = pushButton("renderShowRemove", qtr("Remove"), qtr("Remove the chosen stop (its named view stays)"));
    v->addLayout(row);
    row = new QHBoxLayout;
    m_play = pushButton("renderShowPlay", qtr("Play"), qtr("Full screen from the first stop: → Space or a click: next, ←: back, Esc: end"));
    m_fromHere = pushButton("renderShowFromHere", qtr("From Here"), qtr("Full screen from the chosen stop"));
    v->addLayout(row);
    row = new QHBoxLayout;
    m_autoplay = new QCheckBox(qtr("Go on by itself"), this);
    m_autoplay->setToolTip(qtr("After each stop's time the next one comes; keys and clicks go on sooner"));
    m_loop = new QCheckBox(qtr("Loop"), this);
    row->addWidget(m_autoplay);
    row->addWidget(m_loop);
    v->addLayout(row);
    auto* board = new QPushButton(qtr("Presentation Board..."), this);
    board->setObjectName(QStringLiteral("renderShowBoard"));
    board->setToolTip(qtr("The stops as a storyboard, a picture each: put them in order, group them in sections, write their texts, export a PDF"));
    connect(board, &QPushButton::clicked, this, [this] { if (m_hooks.openBoard) m_hooks.openBoard(); });
    v->addWidget(board);

    m_fields = new QWidget(this);
    auto* form = new QFormLayout(m_fields);
    form->setContentsMargins(0, 4, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_view = new QComboBox(m_fields);
    form->addRow(qtr("View"), m_view);
    m_title = new QLineEdit(m_fields);
    m_title->setPlaceholderText(qtr("A title shown at the stop"));
    form->addRow(qtr("Title"), m_title);
    m_caption = new QPlainTextEdit(m_fields);
    m_caption->setPlaceholderText(qtr("A caption under the title"));
    m_caption->setFixedHeight(64);
    form->addRow(qtr("Caption"), m_caption);
    m_hold = new QDoubleSpinBox(m_fields);
    m_hold->setRange(0, 3600);
    m_hold->setDecimals(1);
    m_hold->setSuffix(qtr(" s"));
    form->addRow(qtr("Stays on screen"), m_hold);
    m_transition = new QComboBox(m_fields);
    m_transition->addItem(qtr("Glide"), QStringLiteral("glide"));
    m_transition->addItem(qtr("Straight cut"), QStringLiteral("cut"));
    m_transition->addItem(qtr("Fade"), QStringLiteral("fade"));
    m_glide = new QDoubleSpinBox(m_fields);
    m_glide->setRange(0, 60);
    m_glide->setDecimals(1);
    m_glide->setSuffix(qtr(" s"));
    auto* tr = new QHBoxLayout;
    tr->addWidget(m_transition, 1);
    tr->addWidget(m_glide);
    form->addRow(qtr("Gets there by"), tr);
    m_scene = new QComboBox(m_fields);
    form->addRow(qtr("Scene"), m_scene);
    m_sunOn = new QCheckBox(m_fields);
    m_sun = new QDoubleSpinBox(m_fields);
    m_sun->setRange(0, 24);
    m_sun->setDecimals(2);
    m_sun->setSingleStep(0.5);
    m_sun->setToolTip(qtr("The sun's hour (14.5 is 14:30), on the Sun settings' day and place"));
    auto* sr = new QHBoxLayout;
    sr->addWidget(m_sunOn);
    sr->addWidget(m_sun, 1);
    form->addRow(qtr("Sun at"), sr);
    m_animate = new QComboBox(m_fields);
    m_animate->addItem(qtr("Nothing"), QString());
    m_animate->addItem(qtr("A slow turn"), QStringLiteral("spin"));
    m_animate->addItem(qtr("A slow walk in"), QStringLiteral("dolly"));
    m_animate->addItem(qtr("The sun going round"), QStringLiteral("sun"));
    form->addRow(qtr("While it stays"), m_animate);
    m_sunTo = new QDoubleSpinBox(m_fields);
    m_sunTo->setRange(0, 24);
    m_sunTo->setDecimals(2);
    m_sunTo->setSingleStep(0.5);
    form->addRow(qtr("Sun goes to"), m_sunTo);
    m_sunNote = new QLabel(m_fields);
    m_sunNote->setObjectName(QStringLiteral("showSunNote"));
    m_sunNote->setWordWrap(true);
    m_sunNote->hide();
    form->addRow(m_sunNote);
    m_layerState = new QComboBox(m_fields);
    m_layerState->setToolTip(qtr("A saved layer state: the layers it turns off are hidden in the render window at this stop"));
    form->addRow(qtr("Layer state"), m_layerState);
    m_walk = new QCheckBox(qtr("Walk here"), m_fields);
    m_walk->setToolTip(qtr("Once there, you walk from the view (W A S D, the mouse); Enter or PageDown goes on"));
    form->addRow(QString(), m_walk);
    v->addWidget(m_fields);

    connect(m_list, &QListWidget::currentRowChanged, this, [this] {
        fillFields();
        if (!m_filling && current() >= 0 && m_hooks.chosen) m_hooks.chosen(current());
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] {
        if (m_hooks.preview && current() >= 0) m_hooks.preview(current());
    });
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, [this] {
        // the new order from the rows' own indices
        std::vector<dn::render::ShowStop> order;
        for (int r = 0; r < m_list->count(); ++r) {
            const int i = m_list->item(r)->data(Qt::UserRole).toInt();
            if (i >= 0 && i < int(m_show.stops.size())) order.push_back(m_show.stops[size_t(i)]);
        }
        if (order.size() != m_show.stops.size()) return refresh();
        const int now = m_list->currentRow();
        change([&](dn::render::Show& s) { s.stops = order; }, qtr("Presentation: reorder"));
        setCurrent(now);
    });
    connect(m_add, &QPushButton::clicked, this, [this] {
        const QString name = m_hooks.addView ? m_hooks.addView() : QString();
        if (name.isEmpty()) return;
        const int at = current() >= 0 ? current() + 1 : int(m_show.stops.size());
        change([&](dn::render::Show& s) {
            dn::render::ShowStop st;
            st.view = name.toStdString();
            if (at > 0 && at <= int(s.stops.size())) st.section = s.stops[size_t(at - 1)].section;
            s.stops.insert(s.stops.begin() + std::min<size_t>(size_t(at), s.stops.size()), st);
        }, qtr("Presentation: add a stop"));
        setCurrent(at);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int i = current();
        if (i < 0) return;
        change([&](dn::render::Show& s) { s.stops.erase(s.stops.begin() + i); }, qtr("Presentation: remove a stop"));
        setCurrent(std::min(i, int(m_show.stops.size()) - 1));
    });
    connect(m_play, &QPushButton::clicked, this, [this] { if (m_hooks.play && !m_show.stops.empty()) m_hooks.play(0); });
    connect(m_fromHere, &QPushButton::clicked, this, [this] { if (m_hooks.play && current() >= 0) m_hooks.play(current()); });
    connect(m_autoplay, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_filling) change([&](dn::render::Show& s) { s.autoplay = on; }, qtr("Presentation: go on by itself"));
    });
    connect(m_loop, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_filling) change([&](dn::render::Show& s) { s.loop = on; }, qtr("Presentation: loop"));
    });
    const QString edit = qtr("Presentation: edit a stop");
    for (QComboBox* c : {m_view, m_transition, m_scene, m_layerState, m_animate})
        connect(c, &QComboBox::activated, this, [this, edit] { fieldsChanged(edit); });
    connect(m_title, &QLineEdit::editingFinished, this, [this, edit] { fieldsChanged(edit); });
    for (QDoubleSpinBox* b : {m_hold, m_glide, m_sun, m_sunTo})
        connect(b, &QDoubleSpinBox::editingFinished, this, [this, edit] { fieldsChanged(edit); });
    for (QCheckBox* b : {m_sunOn, m_walk})
        connect(b, &QCheckBox::toggled, this, [this, edit] { fieldsChanged(edit); });
    auto* captionTimer = new QTimer(this);
    captionTimer->setSingleShot(true);
    captionTimer->setInterval(700);
    connect(m_caption, &QPlainTextEdit::textChanged, this, [this, captionTimer] { if (!m_filling) captionTimer->start(); });
    connect(captionTimer, &QTimer::timeout, this, [this, edit] { fieldsChanged(edit); });
    refresh();
}

int RenderShowPanel::current() const { return m_list->currentRow(); }

void RenderShowPanel::setCurrent(int i)
{
    if (i >= 0 && i < m_list->count()) m_list->setCurrentRow(i);
}

void RenderShowPanel::refresh()
{
    const dn::render::Show s = dn::render::documentShow(m_doc);
    const int keep = m_list->currentRow();
    m_show = s;
    m_filling = true;
    m_list->clear();
    for (size_t i = 0; i < s.stops.size(); ++i) {
        const auto& st = s.stops[i];
        QString text = QStringLiteral("%1  %2").arg(i + 1).arg(QString::fromStdString(st.view));
        if (!st.title.empty()) text += QStringLiteral(" · ") + QString::fromStdString(st.title);
        if (dn::namedViewIndex(m_doc.namedViews(), st.view) < 0) text += qtr(" (no such view)");
        auto* item = new QListWidgetItem(text, m_list);
        item->setData(Qt::UserRole, int(i));
    }
    m_autoplay->setChecked(s.autoplay);
    m_loop->setChecked(s.loop);
    m_filling = false;
    if (m_list->count()) m_list->setCurrentRow(std::clamp(keep, 0, m_list->count() - 1));
    m_remove->setEnabled(m_list->count() > 0);
    m_play->setEnabled(m_list->count() > 0);
    m_fromHere->setEnabled(m_list->count() > 0);
    fillFields();
}

void RenderShowPanel::fillFields()
{
    const int i = current();
    m_fields->setEnabled(i >= 0 && i < int(m_show.stops.size()));
    if (!m_fields->isEnabled()) return;
    const auto& st = m_show.stops[size_t(i)];
    m_filling = true;
    m_view->clear();
    for (const dn::NamedView& nv : m_doc.namedViews()) m_view->addItem(QString::fromStdString(nv.name), QString::fromStdString(nv.name));
    if (m_view->findData(QString::fromStdString(st.view)) < 0) m_view->addItem(QString::fromStdString(st.view) + qtr(" (missing)"), QString::fromStdString(st.view));
    m_view->setCurrentIndex(m_view->findData(QString::fromStdString(st.view)));
    m_title->setText(QString::fromStdString(st.title));
    m_caption->setPlainText(QString::fromStdString(st.caption));
    m_hold->setValue(st.hold);
    m_transition->setCurrentIndex(std::max(0, m_transition->findData(QString::fromStdString(st.transition))));
    m_glide->setValue(st.glide);
    m_glide->setEnabled(st.transition != "cut");
    m_scene->clear();
    m_scene->addItem(qtr("The document's"), QString());
    for (const QString& n : m_hooks.scenes ? m_hooks.scenes() : QStringList()) m_scene->addItem(qtr(n.toUtf8().constData()), n);
    m_scene->setCurrentIndex(std::max(0, m_scene->findData(QString::fromStdString(st.scene))));
    m_sunOn->setChecked(st.sun.has_value());
    m_sun->setValue(st.sun.value_or(14));
    m_sun->setEnabled(st.sun.has_value());
    m_animate->setCurrentIndex(std::max(0, m_animate->findData(QString::fromStdString(st.animate))));
    m_sunTo->setValue(st.sunTo.value_or(std::min(24.0, st.sun.value_or(14) + 4)));
    m_sunTo->setEnabled(st.animate == "sun");
    m_sunTo->setToolTip(qtr("From %1 to this hour while the stop stays").arg(hourText(st.sun.value_or(14))));
    m_layerState->clear();
    m_layerState->addItem(qtr("As they are"), QString());
    for (const auto& ls : m_doc.layerStates()) m_layerState->addItem(QString::fromStdString(ls.name), QString::fromStdString(ls.name));
    if (!st.layerState.empty() && m_layerState->findData(QString::fromStdString(st.layerState)) < 0)
        m_layerState->addItem(QString::fromStdString(st.layerState) + qtr(" (missing)"), QString::fromStdString(st.layerState));
    m_layerState->setCurrentIndex(std::max(0, m_layerState->findData(QString::fromStdString(st.layerState))));
    m_walk->setChecked(st.walk);
    m_filling = false;
    refreshSunNote();
}

QString RenderShowPanel::sunNote(const dn::Document& doc, const dn::render::ShowStop& stop)
{
    if (!stop.sun) return {};
    if (const std::string own = dn::render::sceneWithoutSun(doc, stop); !own.empty())
        return qtr("The %1 scene has its own lights: the sun's hour changes nothing there (Daylight and Waterfront follow it).")
            .arg(qtr(own.c_str()));
    const dn::render::StopSun s = dn::render::stopSun(stop, dn::shadowSettings());
    if (!s.cut) return {};
    if (!s.up) return qtr("The sun does not come up on the Sun settings' day and place: the stop shows the sun as without an hour.");
    const QString rise = hourText((*s.up)[0]), set = hourText((*s.up)[1]);
    if (s.path.empty())
        return qtr("The sun is down at %1 on the Sun settings' day (it is up from %2 to %3): the stop shows the sun as without an hour.")
            .arg(hourText(*stop.sun), rise, set);
    return qtr("The sun is down for part of the way (it is up from %1 to %2): here it goes from %3 to %4.")
        .arg(rise, set, hourText(s.from), hourText(s.to));
}

void RenderShowPanel::refreshSunNote()
{
    const int i = current();
    const QString note = i >= 0 && i < int(m_show.stops.size()) ? sunNote(m_doc, m_show.stops[size_t(i)]) : QString();
    if (note != m_sunNote->text()) m_sunNote->setText(note);
    m_sunNote->setVisible(!note.isEmpty());
}

void RenderShowPanel::fieldsChanged(const QString& undoName)
{
    if (m_filling) return;
    const int i = current();
    if (i < 0 || i >= int(m_show.stops.size())) return;
    dn::render::ShowStop st = m_show.stops[size_t(i)];
    st.view = m_view->currentData().toString().toStdString();
    st.title = m_title->text().toStdString();
    st.caption = m_caption->toPlainText().toStdString();
    st.hold = m_hold->value();
    st.transition = m_transition->currentData().toString().toStdString();
    st.glide = m_glide->value();
    st.scene = m_scene->currentData().toString().toStdString();
    st.sun = m_sunOn->isChecked() ? std::optional<double>(m_sun->value()) : std::nullopt;
    st.animate = m_animate->currentData().toString().toStdString();
    st.sunTo = st.animate == "sun" ? std::optional<double>(m_sunTo->value()) : std::nullopt;
    if (st.animate == "sun" && !st.sun) st.sun = m_sun->value();
    st.layerState = m_layerState->currentData().toString().toStdString();
    st.walk = m_walk->isChecked();
    if (st == m_show.stops[size_t(i)]) return;
    change([&](dn::render::Show& s) { s.stops[size_t(i)] = st; }, undoName);
    setCurrent(i);
}

void RenderShowPanel::change(const std::function<void(dn::render::Show&)>& f, const QString& undoName)
{
    dn::render::Show s = m_show;
    f(s);
    if (s == m_show) return;
    if (m_hooks.setShow) m_hooks.setShow(s, undoName);
    refresh();
}

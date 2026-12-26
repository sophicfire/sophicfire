// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GenerativePanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

#include "Language.h"
#include "core/CommandRunner.h"

namespace {

using Kind = dn::PanelSpec::Row::Kind;
constexpr int kSteps = 1000;  // a slider's places, when its numbers are not whole

const dn::OptionState* optionOf(const dn::Prompt& p, const QString& name)
{
    for (const auto& o : p.options)
        if (name == QLatin1String(o.name.c_str())) return &o;
    return nullptr;
}

}  // namespace

// A Gallery picture: its lines fitted into a square, drawn at the screen's own density.
QIcon galleryPictureIcon(const dn::PanelSpec::Row::Picture& pic, int side, double ratio)
{
    ON_BoundingBox box;
    for (const auto& l : pic.lines)
        for (const auto& q : l) box.Set(ON_3dPoint(q), true);
    QPixmap px(QSize(side, side) * ratio);
    px.setDevicePixelRatio(ratio);
    px.fill(Qt::transparent);
    if (!box.IsValid()) return QIcon(px);
    const double big = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, 1e-9}), k = (side - 5) / big;
    const ON_3dPoint mid = box.Center();
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    for (const auto& l : pic.lines)
        for (size_t i = 0; i < l.size(); ++i) {
            const QPointF q(side / 2.0 + (l[i].x - mid.x) * k, side / 2.0 - (l[i].y - mid.y) * k);
            if (i) path.lineTo(q);
            else path.moveTo(q);
        }
    QPainter g(&px);
    g.setRenderHint(QPainter::Antialiasing);
    if (pic.fill) g.fillPath(path, QColor(0x2B, 0x2F, 0x36));
    else g.strokePath(path, QPen(QColor(0x2B, 0x2F, 0x36), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    return QIcon(px);
}

const char* galleryButtonStyle()
{
    return "QToolButton { border: 1px solid #D3D6DA; border-radius: 5px; background: #FFFFFF; color: #2B2F36; }"
           "QToolButton:hover { border-color: #8FB4F0; }"
           "QToolButton:checked { border: 2px solid #1F6FEB; background: #E6F0FF; }";
}

GenerativePanel::GenerativePanel(dn::CommandRunner& runner, std::function<void()> after, QWidget* parent)
    : QWidget(parent), m_runner(runner), m_after(std::move(after))
{
    setObjectName(QStringLiteral("generativePanel"));
    auto* outside = new QVBoxLayout(this);
    outside->setContentsMargins(0, 0, 0, 0);
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_page = new QWidget(m_scroll);
    m_scroll->setWidget(m_page);
    outside->addWidget(m_scroll);
    auto* box = new QVBoxLayout(m_page);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* titleRow = new QHBoxLayout;
    m_icon = new QLabel(m_page);
    m_title = new QLabel(m_page);
    QFont f = m_title->font();
    f.setBold(true);
    m_title->setFont(f);
    titleRow->addWidget(m_icon);
    titleRow->addWidget(m_title);
    titleRow->addStretch(1);
    box->addLayout(titleRow);
    // What the tool makes, then what to do now (PanelSpec::about, step). Light colours: the interface is light only.
    m_about = new QLabel(m_page);
    m_about->setObjectName(QStringLiteral("generativeAbout"));
    m_about->setWordWrap(true);
    m_about->setStyleSheet(QStringLiteral("color: #4A4F57;"));
    box->addWidget(m_about);
    m_step = new QLabel(m_page);
    m_step->setObjectName(QStringLiteral("generativeStep"));
    m_step->setWordWrap(true);
    m_step->setStyleSheet(QStringLiteral("background: #EAF2FB; border: 1px solid #B9D2EE; border-radius: 5px; padding: 6px; color: #1F3A5F;"));
    box->addWidget(m_step);
    m_body = new QWidget(m_page);
    box->addWidget(m_body);
    m_done = new QPushButton(qtr("Done"), m_page);
    m_done->setObjectName(QStringLiteral("generativeDone"));
    m_done->setDefault(true);
    connect(m_done, &QPushButton::clicked, this, [this] {
        flush();
        if (!running()) return;
        // Asked to pick objects and none is picked: Enter would end the command with nothing made. It stays, and says so.
        if (m_runner.prompt().selectObjects && m_runner.document().selected().empty()) {
            m_nothingPicked = true;
            refresh();
            return;
        }
        m_runner.typed(std::string());
        if (m_after) m_after();
    });
    box->addWidget(m_done);
    m_hint = new QLabel(m_page);
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(m_hint);
    box->addStretch(1);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(60);
    connect(m_timer, &QTimer::timeout, this, [this] { flush(); });
}

bool GenerativePanel::running() const { return m_runner.active() && m_runner.prompt().panel; }

void GenerativePanel::build(const dn::PanelSpec& spec)
{
    m_command = QString::fromStdString(spec.command);
    m_rows.clear();
    m_pending.clear();
    auto* old = m_body;
    m_body = new QWidget(m_page);
    m_page->layout()->replaceWidget(old, m_body);
    old->hide();
    old->deleteLater();
    m_icon->setPixmap(QIcon(QString::fromStdString(spec.icon)).pixmap(22, 22));
    m_title->setText(qtr(spec.title.c_str()));
    m_hint->setText(qtr(spec.hint.c_str()));
    m_nothingPicked = false;
    auto* form = new QGridLayout(m_body);
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(6);
    form->setColumnStretch(1, 1);
    int at = 0;
    for (const auto& s : spec.rows) {
        const QString option = QString::fromStdString(s.option);
        const QString label = qtr(s.label.c_str()), tip = qtr(s.tip.c_str());
        Row row;
        if (s.kind == Kind::Slider || s.kind == Kind::Choice) {
            row.label = new QLabel(label, m_body);
            row.label->setToolTip(tip);
            form->addWidget(row.label, at, 0);
        }
        if (s.kind == Kind::Slider) {
            row.slider = new QSlider(Qt::Horizontal, m_body);
            row.slider->setToolTip(tip);
            row.spin = new QDoubleSpinBox(m_body);
            row.spin->setToolTip(tip);
            row.spin->setKeyboardTracking(false);
            row.spin->setFixedWidth(92);  // its widest number would leave the slider no room
            form->addWidget(row.slider, at, 1);
            form->addWidget(row.spin, at, 2);
            connect(row.slider, &QSlider::valueChanged, this, [this, option](int v) {
                const Row& r = m_rows[option];
                const double value = r.whole ? v : r.lo + (r.hi - r.lo) * v / kSteps;
                {
                    const QSignalBlocker b(r.spin);
                    r.spin->setValue(value);
                }
                m_pending[option] = value;
                m_timer->start();
            });
            connect(row.slider, &QSlider::sliderReleased, this, [this] { flush(); });
            connect(row.spin, &QDoubleSpinBox::valueChanged, this, [this, option](double v) {
                m_pending.erase(option);
                type(QStringLiteral("%1=%2").arg(option, QString::number(v, 'g', 10)));
            });
        } else if (s.kind == Kind::Choice) {
            row.choice = new QComboBox(m_body);
            row.choice->setToolTip(tip);
            for (size_t i = 0; i < s.choices.size(); ++i) {
                const std::string &c = s.choices[i], &name = i < s.names.size() ? s.names[i] : c;
                row.choice->addItem(name.empty() ? QStringLiteral("\u2014") : qtr(name.c_str()), QString::fromStdString(c));
            }
            form->addWidget(row.choice, at, 1, 1, 2);
            QComboBox* box = row.choice;
            connect(box, &QComboBox::activated, this, [this, option, box](int) { if (!box->currentData().toString().isEmpty()) type(QStringLiteral("%1=%2").arg(option, box->currentData().toString())); });
        } else if (s.kind == Kind::Toggle) {
            row.toggle = new QCheckBox(label, m_body);
            row.toggle->setToolTip(tip);
            form->addWidget(row.toggle, at, 0, 1, 3);
            connect(row.toggle, &QCheckBox::clicked, this, [this, option](bool on) { type(QStringLiteral("%1=%2").arg(option, on ? QStringLiteral("Yes") : QStringLiteral("No"))); });
        } else if (s.kind == Kind::Gallery) {
            row.label = new QLabel(label, m_body);
            row.label->setToolTip(tip);
            form->addWidget(row.label, at++, 0, 1, 3);
            row.gallery = new QWidget(m_body);
            auto* grid = new QGridLayout(row.gallery);
            grid->setContentsMargins(0, 0, 0, 4);
            grid->setSpacing(3);
            constexpr int kAcross = 4;
            for (size_t i = 0; i < s.choices.size(); ++i) {
                const QString value = QString::fromStdString(s.choices[i]);
                auto* b = new QToolButton(row.gallery);
                b->setCheckable(true);
                b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                b->setIconSize(QSize(38, 38));
                if (s.pictures && i < s.pictures->size()) b->setIcon(galleryPictureIcon((*s.pictures)[i], 38, devicePixelRatioF()));
                QFont small = b->font();
                small.setPointSizeF(small.pointSizeF() * 0.8);
                b->setFont(small);
                const QString word = qtr((i < s.names.size() ? s.names[i] : s.choices[i]).c_str());
                b->setText(b->fontMetrics().elidedText(word, Qt::ElideRight, 56));
                b->setToolTip(word);
                b->setFixedSize(60, 60);
                b->setFocusPolicy(Qt::NoFocus);
                b->setStyleSheet(QString::fromLatin1(galleryButtonStyle()));
                grid->addWidget(b, int(i) / kAcross, int(i) % kAcross);
                connect(b, &QToolButton::clicked, this, [this, option, value] {
                    type(QStringLiteral("%1=%2").arg(option, value));
                    refresh();
                });
                row.pictures[value] = b;
            }
            grid->setColumnStretch(kAcross, 1);
            form->addWidget(row.gallery, at, 0, 1, 3);
        } else {
            row.button = new QPushButton(label, m_body);
            row.button->setToolTip(tip);
            form->addWidget(row.button, at, 0, 1, 3);
            connect(row.button, &QPushButton::clicked, this, [this, option] { type(option); });
        }
        for (QWidget* w : {static_cast<QWidget*>(row.slider), static_cast<QWidget*>(row.spin), static_cast<QWidget*>(row.choice)})
            if (w) w->installEventFilter(this);
        m_rows[option] = row;
        ++at;
    }
}

bool GenerativePanel::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() != QEvent::Wheel) return QWidget::eventFilter(o, e);
    e->ignore();  // on to the scroll area
    return true;
}

void GenerativePanel::type(const QString& text)
{
    if (!running()) return;
    m_runner.typed(text.toStdString());
    refresh();
    if (m_after) m_after();
}

void GenerativePanel::flush()
{
    m_timer->stop();
    const auto pending = std::move(m_pending);
    m_pending.clear();
    for (const auto& [option, value] : pending) type(QStringLiteral("%1=%2").arg(option, QString::number(value, 'g', 10)));
}

QSlider* GenerativePanel::slider(const QString& o) const { const auto it = m_rows.find(o); return it == m_rows.end() ? nullptr : it->second.slider; }
QDoubleSpinBox* GenerativePanel::spin(const QString& o) const { const auto it = m_rows.find(o); return it == m_rows.end() ? nullptr : it->second.spin; }
QComboBox* GenerativePanel::choice(const QString& o) const { const auto it = m_rows.find(o); return it == m_rows.end() ? nullptr : it->second.choice; }
QCheckBox* GenerativePanel::toggle(const QString& o) const { const auto it = m_rows.find(o); return it == m_rows.end() ? nullptr : it->second.toggle; }
QToolButton* GenerativePanel::picture(const QString& o, const QString& c) const
{
    const auto it = m_rows.find(o);
    if (it == m_rows.end()) return nullptr;
    const auto p = it->second.pictures.find(c);
    return p == it->second.pictures.end() ? nullptr : p->second;
}
QPushButton* GenerativePanel::button(const QString& o) const { const auto it = m_rows.find(o); return it == m_rows.end() ? nullptr : it->second.button; }
bool GenerativePanel::rowShown(const QString& o) const { const auto it = m_rows.find(o); return it != m_rows.end() && it->second.shown; }

void GenerativePanel::refresh()
{
    if (!running()) return;
    const dn::Prompt& p = m_runner.prompt();
    const auto spec = p.panel;
    if (m_command != QLatin1String(spec->command.c_str())) build(*spec);
    m_hint->setText(qtr(spec->hint.c_str()));
    m_hint->setVisible(!spec->hint.empty());
    m_about->setText(qtr(spec->about.c_str()));
    m_about->setVisible(!spec->about.empty());
    if (!p.selectObjects || !m_runner.document().selected().empty()) m_nothingPicked = false;
    QString step = qtr(spec->step.c_str());
    if (m_nothingPicked) step += (step.isEmpty() ? QString() : QStringLiteral("\n\n")) + qtr("Nothing is selected yet: click the object in a view first.");
    m_step->setText(step);
    m_step->setVisible(!step.isEmpty());
    m_done->setText(spec->done.empty() ? qtr("Done") : qtr(spec->done.c_str()));
    m_done->setEnabled(spec->ready);
    for (const auto& s : spec->rows) {
        const QString option = QString::fromStdString(s.option);
        Row& r = m_rows[option];
        const dn::OptionState* o = optionOf(p, option);
        r.shown = o != nullptr;
        for (QWidget* w : {static_cast<QWidget*>(r.label), static_cast<QWidget*>(r.slider), static_cast<QWidget*>(r.spin),
                           static_cast<QWidget*>(r.choice), static_cast<QWidget*>(r.toggle), static_cast<QWidget*>(r.button), r.gallery})
            if (w) w->setVisible(r.shown);
        if (!o) continue;
        const QString v = QString::fromStdString(o->value);
        if (r.slider) {
            const QSignalBlocker b1(r.slider), b2(r.spin);
            r.whole = s.decimals == 0;
            r.lo = s.lo, r.hi = s.hi;
            r.slider->setRange(r.whole ? int(std::lround(s.lo)) : 0, r.whole ? int(std::lround(s.hi)) : kSteps);
            r.spin->setRange(s.min, s.max);
            r.spin->setDecimals(s.decimals);
            if (!r.whole && s.hi > s.lo) r.spin->setSingleStep(std::pow(10.0, std::floor(std::log10((s.hi - s.lo) / 20))));
            if (m_pending.count(option)) continue;
            bool ok = false;
            const double value = v.toDouble(&ok);
            const bool self = !ok && !s.zero.empty();  // "Auto": the slider's left end
            r.spin->setSpecialValueText(s.zero.empty() ? QString() : qtr(s.zero.c_str()));
            r.slider->setEnabled(ok || self), r.spin->setEnabled(ok || self);
            if (self) {
                if (!r.slider->isSliderDown()) r.slider->setValue(r.slider->minimum());
                r.spin->setValue(r.spin->minimum());
            }
            if (!ok) continue;
            if (!r.slider->isSliderDown()) r.slider->setValue(int(std::lround(r.whole ? value : (value - r.lo) / std::max(r.hi - r.lo, 1e-300) * kSteps)));
            if (std::abs(r.spin->value() - value) > 0.5 * std::pow(10.0, -s.decimals)) r.spin->setValue(value);
        } else if (r.choice) {
            const QSignalBlocker b(r.choice);
            r.choice->setCurrentIndex(std::max(0, r.choice->findData(v)));
        } else if (r.gallery) {
            for (auto& [value, b] : r.pictures) b->setChecked(value == v);
        } else if (r.toggle) {
            const QSignalBlocker b(r.toggle);
            r.toggle->setChecked(v == QLatin1String("Yes"));
        }
    }
}

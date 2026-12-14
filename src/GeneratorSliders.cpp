// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card GENSLIDER (docs/commands/code_generators.md §10): a code generator's parameters as sliders, switches and boxes
// (GeneratorSliders.h).
#include "GeneratorSliders.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "core/Document.h"
#include "core/Generators.h"
#include "core/ToolsFiles.h"

namespace gen = dn::gen;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

// Decimals a number box shows for a step (10 -> 0, 0.25 -> 2); 3 when there is no step.
int decimalsFor(const gen::Param& p, double step)
{
    if (p.type == "integer") return 0;
    if (!p.step) {  // whole numbers all round (4500, 2000 ... min 1400): none; else three
        const auto whole = [](double x) { return std::abs(x - std::round(x)) < 1e-9; };
        const bool w = p.value.isNumber() && whole(p.value.n) && (!p.min || whole(*p.min)) && (!p.max || whole(*p.max)) &&
                       (p.min && p.max ? *p.max - *p.min >= 50 : std::abs(p.value.n) >= 50);
        return w ? 0 : 3;
    }
    int d = 0;
    double s = step;
    while (d < 6 && std::abs(s - std::round(s)) > 1e-9) s *= 10, ++d;
    return d;
}

QString seconds(double s)
{
    if (s < 0) return qtr("not run here yet");
    if (s < 1) return qtr("%1 ms a run", QString::number(int(std::round(s * 1000))));
    return qtr("%1 s a run", QString::number(s, 'f', 1));
}

}  // namespace

// ---- the switch --------------------------------------------------------------------------------------------------------------

GenSwitch::GenSwitch(QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
}

QSize GenSwitch::sizeHint() const { return {36, 20}; }

void GenSwitch::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 2, -1, -2);
    const QColor on(0x1F, 0x6F, 0xEB), off(0xC4, 0xC7, 0xCC);  // the icons' blue when on (the palette's highlight is grey in an inactive window)
    p.setPen(Qt::NoPen);
    QColor track = isChecked() ? on : off;
    if (!isEnabled()) track.setAlpha(90);
    p.setBrush(track);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    const double d = r.height() - 4;
    const double x = isChecked() ? r.right() - 2 - d : r.left() + 2;
    p.setBrush(isEnabled() ? QColor(Qt::white) : QColor(235, 235, 235));
    p.drawEllipse(QRectF(x, r.top() + 2, d, d));
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(on, 1));
        p.drawRoundedRect(r.adjusted(-1, -1, 1, 1), r.height() / 2 + 1, r.height() / 2 + 1);
    }
}

// ---- the rows ------------------------------------------------------------------------------------------------------------------

struct GeneratorSliders::Row {
    gen::Param p;
    gen::SliderScale sc;
    int positions = 1000;
    QSlider* slider = nullptr;
    QDoubleSpinBox* box = nullptr;
    QDoubleSpinBox* pt[3] = {nullptr, nullptr, nullptr};
    GenSwitch* sw = nullptr;
    QLineEdit* line = nullptr;
    QTimer* typed = nullptr;  // a number box's value runs a moment after the last change (arrows held, typed and Return)
    double shown = 0;         // the number the run has now
};

GeneratorSliders::GeneratorSliders(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks)), m_drag(doc)
{
    setObjectName(QStringLiteral("GeneratorSliders"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("genSliderTitle"));
    m_title->setWordWrap(true);
    QFont f = m_title->font();
    f.setBold(true);
    m_title->setFont(f);
    v->addWidget(m_title);
    m_trust = new QLabel(this);
    m_trust->setObjectName(QStringLiteral("genSliderTrust"));
    m_trust->setWordWrap(true);
    v->addWidget(m_trust);
    m_allow = new QPushButton(qtr("Run once with these values..."), this);
    m_allow->setObjectName(QStringLiteral("genSliderAllow"));
    m_allow->setToolTip(qtr("Runs RunGenerator Id= with the values the run has; Sophicfire asks you first whether this script may run. A yes is kept for this exact code, and the sliders work from then on."));
    connect(m_allow, &QPushButton::clicked, this, [this] {
        const dn::ObjectId id = objectId();
        if (!id || !m_hooks.run) return;
        m_hooks.run(QStringLiteral("RunGenerator Id=%1").arg(qulonglong(id)));
        m_key.clear();
        refresh();
        if (m_hooks.changed) m_hooks.changed();
    });
    v->addWidget(m_allow);
    m_rowsBox = new QWidget(this);
    m_form = new QFormLayout(m_rowsBox);
    m_form->setContentsMargins(0, 2, 0, 2);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    v->addWidget(m_rowsBox);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("genSliderStatus"));
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont sf = m_status->font();
    sf.setPointSizeF(sf.pointSizeF() * 0.92);
    m_status->setFont(sf);
    v->addWidget(m_status);
    m_empty = new QLabel(qtr("Select an object a code generator made: its parameters show here as sliders, switches and boxes. "
                             "A change runs the generator again in place (one undo step); RunGenerator opens the model's generators."),
                         this);
    m_empty->setObjectName(QStringLiteral("genSliderEmpty"));
    m_empty->setWordWrap(true);
    v->addWidget(m_empty);
    m_drag.setRunner([this](const std::string& line) { return m_hooks.run && m_hooks.run(q(line)); });
    m_drag.setTakenBack([this] {
        if (m_hooks.takenBack) m_hooks.takenBack();
    });
    setHooks(m_hooks);
    rebuild();
}

GeneratorSliders::~GeneratorSliders() = default;

void GeneratorSliders::setHooks(Hooks hooks)
{
    m_hooks = std::move(hooks);
    m_drag.setActions(m_hooks.actions ? m_hooks.actions() : nullptr);
}

void GeneratorSliders::setLiveBelow(double s)
{
    m_liveBelow = s;
    m_drag.setLiveBelow(s);
    updateTitle();
}

dn::ObjectId GeneratorSliders::objectId() const
{
    if (m_runId.isEmpty()) return 0;
    const gen::Store s = gen::readStore(m_doc);
    for (const gen::Run& r : s.runs)
        if (q(r.id) == m_runId) {
            const auto ids = gen::runObjects(r, m_doc);
            return ids.empty() ? 0 : ids.front();
        }
    return 0;
}

void GeneratorSliders::showObject(dn::ObjectId id)
{
    if (m_drag.active()) return;
    const dn::Object* o = id ? m_doc.find(id) : nullptr;
    const gen::Store s = o ? gen::readStore(m_doc) : gen::Store{};
    const auto og = o ? gen::objectGenerator(s, m_doc, *o) : std::nullopt;
    const QString run = og && og->generator ? q(og->run->id) : QString();
    if (run != m_runId) {
        m_runId = run;
        m_key.clear();
    }
    refresh();
}

void GeneratorSliders::followSelection()
{
    if (m_drag.active()) return;
    const auto sel = m_doc.selected();
    if (sel.empty()) {  // nothing selected: the run shown stays while it is there
        if (!objectId()) m_runId.clear(), m_key.clear();
        refresh();
        return;
    }
    const gen::Store s = gen::readStore(m_doc);
    for (dn::ObjectId id : sel)
        if (const dn::Object* o = m_doc.find(id))
            if (const auto og = gen::objectGenerator(s, m_doc, *o); og && og->generator) {
                showObject(id);
                return;
            }
    showObject(0);
}

void GeneratorSliders::refresh()
{
    if (m_drag.active()) return;
    // What the controls are made from: the run, its generator (code and parameters) and whether it is trusted.
    QString key;
    const gen::Store s = gen::readStore(m_doc);
    const gen::Run* run = nullptr;
    for (const gen::Run& r : s.runs)
        if (q(r.id) == m_runId) run = &r;
    const gen::Generator* g = run ? gen::findGenerator(s, run->generator) : nullptr;
    if (!run || !g || gen::runObjects(*run, m_doc).empty()) {
        m_runId.clear();
    } else {
        key = m_runId + u'|' + q(g->name) + u'|' + q(g->sha256) + (gen::trusted(*g) ? u'T' : u'F');
        for (const gen::Param& p : g->params) key += u'|' + q(p.name + ":" + p.type + ":" + dn::json::write(gen::paramJson(p)));
    }
    if (key != m_key) {
        m_key = key;
        rebuild();
    } else {
        updateValues();
    }
}

void GeneratorSliders::rebuild()
{
    while (m_form->rowCount() > 0) m_form->removeRow(0);
    m_rows.clear();
    const gen::Store s = gen::readStore(m_doc);
    const gen::Run* run = nullptr;
    for (const gen::Run& r : s.runs)
        if (q(r.id) == m_runId) run = &r;
    const gen::Generator* g = run ? gen::findGenerator(s, run->generator) : nullptr;
    const bool any = run && g;
    m_empty->setVisible(!any);
    m_title->setVisible(any && m_titleShown);
    m_rowsBox->setVisible(any);
    m_status->setVisible(any);
    m_generator = any ? q(g->name) : QString();
    m_trusted = any && gen::trusted(*g);
    m_trust->setVisible(any && !m_trusted);
    m_allow->setVisible(any && !m_trusted);
    m_status->clear();
    if (!any) return;
    if (!m_trusted)
        m_trust->setText(qtr("Not run from here: %1. A slider never runs a script this Sophicfire does not trust; Run once... asks you first.",
                             gen::unchanged(*g) ? qtr("its script was not saved in this Sophicfire (a model from elsewhere): it has not run here yet")
                                                : qtr("its script was changed since it was saved (its SHA-256 no longer matches the one kept with it)")));
    for (const gen::Param& p : g->params) {
        auto r = std::make_unique<Row>();
        r->p = p;
        const dn::json::Value* now = run->values.get(p.name);
        const dn::json::Value v = now ? *now : p.value;
        const QString name = q(p.name);
        QWidget* field = nullptr;
        if (p.type == "number" || p.type == "integer") {
            r->shown = v.isNumber() ? v.n : 0;
            r->sc = gen::sliderScale(p, r->shown);
            const double n = (r->sc.max - r->sc.min) / r->sc.step;
            r->positions = n >= 1 && n <= 100000 ? int(std::round(n)) : 1000;
            field = new QWidget(m_rowsBox);
            auto* h = new QHBoxLayout(field);
            h->setContentsMargins(0, 0, 0, 0);
            r->slider = new QSlider(Qt::Horizontal, field);
            r->slider->setObjectName(QStringLiteral("genSlider.") + name);
            r->slider->setRange(0, r->positions);
            r->slider->setPageStep(std::max(1, r->positions / 10));
            r->slider->setMinimumWidth(90);
            r->box = new QDoubleSpinBox(field);
            r->box->setObjectName(QStringLiteral("genValue.") + name);
            r->box->setDecimals(decimalsFor(p, r->sc.step));
            r->box->setRange(p.min ? *p.min : -1e12, p.max ? *p.max : 1e12);
            r->box->setSingleStep(r->sc.step);
            r->box->setKeyboardTracking(false);
            r->box->setMinimumWidth(72);
            h->addWidget(r->slider, 1);
            h->addWidget(r->box);
            r->typed = new QTimer(field);
            r->typed->setSingleShot(true);
            r->typed->setInterval(300);
            Row* rp = r.get();
            connect(r->typed, &QTimer::timeout, this, [this, rp] {
                const double x = gen::snapValue(rp->p, rp->box->value());
                if (x != rp->shown) commitValue(q(rp->p.name), q(dn::actionNumberWord(x)));
            });
            connect(r->box, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, rp](double) {
                if (m_updating || m_drag.active()) return;
                rp->typed->start();
            });
            connect(r->slider, &QSlider::sliderPressed, this, [this, name] { beginDrag(name); });
            connect(r->slider, &QSlider::sliderReleased, this, [this] {
                if (m_drag.active()) endDrag();
            });
            connect(r->slider, &QSlider::valueChanged, this, [this, rp, name](int pos) {
                if (m_updating) return;
                const double x = positionValue(*rp, pos);
                if (m_drag.active()) {
                    dragTo(name, x);
                } else {  // a click on the track, the wheel or the arrow keys: as if typed in the box
                    m_updating = true;
                    rp->box->setValue(gen::snapValue(rp->p, x));
                    m_updating = false;
                    rp->typed->start();
                }
            });
        } else if (p.type == "boolean") {
            r->sw = new GenSwitch(m_rowsBox);
            r->sw->setObjectName(QStringLiteral("genSwitch.") + name);
            field = r->sw;
            connect(r->sw, &QAbstractButton::toggled, this, [this, name](bool on) {
                if (!m_updating) commitValue(name, on ? QStringLiteral("Yes") : QStringLiteral("No"));
            });
        } else if (p.type == "point") {
            field = new QWidget(m_rowsBox);
            auto* h = new QHBoxLayout(field);
            h->setContentsMargins(0, 0, 0, 0);
            static const char* const axes[] = {"x", "y", "z"};
            for (int i = 0; i < 3; ++i) {
                auto* b = new QDoubleSpinBox(field);
                b->setObjectName(QStringLiteral("genPoint.%1.%2").arg(name, QLatin1String(axes[i])));
                b->setRange(-1e12, 1e12);
                b->setDecimals(3);
                b->setKeyboardTracking(false);
                b->setToolTip(QString::fromLatin1(axes[i]));
                r->pt[i] = b;
                h->addWidget(b);
                Row* rp = r.get();
                connect(b, &QDoubleSpinBox::editingFinished, this, [this, rp, name] {
                    if (m_updating) return;
                    const QString w = QStringLiteral("%1,%2,%3").arg(q(dn::actionNumberWord(rp->pt[0]->value())), q(dn::actionNumberWord(rp->pt[1]->value())),
                                                                      q(dn::actionNumberWord(rp->pt[2]->value())));
                    const gen::Store st = gen::readStore(m_doc);
                    for (const gen::Run& x : st.runs)
                        if (q(x.id) == m_runId)
                            if (const dn::json::Value* cur = x.values.get(rp->p.name); cur && q(gen::valueWord(rp->p, *cur)) == w) return;
                    commitValue(name, w);
                });
            }
        } else {
            r->line = new QLineEdit(m_rowsBox);
            r->line->setObjectName(QStringLiteral("gen.") + name);  // as the Properties panel named it (card CODEGEN)
            field = r->line;
            Row* rp = r.get();
            connect(r->line, &QLineEdit::returnPressed, this, [this, rp, name] {
                const gen::Store st = gen::readStore(m_doc);
                for (const gen::Run& x : st.runs)
                    if (q(x.id) == m_runId)
                        if (const dn::json::Value* cur = x.values.get(rp->p.name); cur && q(gen::valueWord(rp->p, *cur)) == rp->line->text().trimmed()) return;
                commitValue(name, rp->line->text().trimmed());
            });
        }
        QString tip = q(p.type);
        if (p.min || p.max) tip += QStringLiteral(" %1 .. %2").arg(p.min ? q(dn::actionNumberWord(*p.min)) : QStringLiteral("-"), p.max ? q(dn::actionNumberWord(*p.max)) : QStringLiteral("-"));
        if (p.step) tip += qtr(", step %1", q(dn::actionNumberWord(*p.step)));
        if (!p.about.empty()) tip += QStringLiteral(": ") + q(p.about);
        field->setToolTip(tip);
        field->setEnabled(m_trusted);
        auto* label = new QLabel(name, m_rowsBox);
        label->setToolTip(tip);
        m_form->addRow(label, field);
        label->show();  // at once (a layout shows new children only at the next turn of the event loop)
        field->show();
        m_rows.push_back(std::move(r));
    }
    updateValues();
    updateTitle();
}

void GeneratorSliders::updateValues()
{
    const gen::Store s = gen::readStore(m_doc);
    const gen::Run* run = nullptr;
    for (const gen::Run& r : s.runs)
        if (q(r.id) == m_runId) run = &r;
    if (!run) return;
    m_updating = true;
    for (auto& r : m_rows) {
        const dn::json::Value* now = run->values.get(r->p.name);
        const dn::json::Value v = now ? *now : r->p.value;
        if (r->slider) {
            r->shown = v.isNumber() ? v.n : 0;
            if (r->shown < r->sc.min || r->shown > r->sc.max) {  // typed past an open end: the slider's range follows
                r->sc = gen::sliderScale(r->p, r->shown);
                const double n = (r->sc.max - r->sc.min) / r->sc.step;
                r->positions = n >= 1 && n <= 100000 ? int(std::round(n)) : 1000;
                r->slider->setRange(0, r->positions);
            }
            r->slider->setValue(positionOf(*r, r->shown));
            r->box->setValue(r->shown);
        } else if (r->sw) {
            r->sw->setChecked(v.isBool() && v.b);
        } else if (r->pt[0]) {
            for (int i = 0; i < 3; ++i) r->pt[i]->setValue(v.isArray() && size_t(i) < v.items.size() && v.items[size_t(i)].isNumber() ? v.items[size_t(i)].n : 0);
        } else if (r->line) {
            if (!r->line->hasFocus() || !r->line->isModified()) r->line->setText(q(gen::valueWord(r->p, v)));
            r->line->setModified(false);
        }
    }
    m_updating = false;
    updateTitle();
}

void GeneratorSliders::updateTitle()
{
    if (m_runId.isEmpty()) return;
    const double secs = gen::lastRunSeconds(m_generator.toStdString(), m_runId.toStdString());
    m_liveGuess = secs < 0 || secs < m_liveBelow;
    m_title->setText(qtr("Generator %1 (run %2)", m_generator, m_runId));
    if (!m_trusted) {
        m_title->setToolTip(QString());
        return;
    }
    const QString how = m_liveGuess ? qtr("runs while you drag") : qtr("runs when you let go");
    m_title->setToolTip(qtr("%1: %2. Under 0.2 s a run, a slider runs it while it moves; slower, when you let go. One drag is one undo step.", seconds(secs), how));
    if (!m_drag.active() && m_status->text().isEmpty()) setStatus(qtr("%1: %2.", seconds(secs), how));
}

void GeneratorSliders::setStatus(const QString& s) { m_status->setText(s); }
QString GeneratorSliders::statusText() const { return m_status->text(); }
QString GeneratorSliders::titleText() const { return m_title->text(); }

double GeneratorSliders::positionValue(const Row& r, int pos) const
{
    const double t = r.positions > 0 ? double(pos) / r.positions : 0;
    return gen::snapValue(r.p, r.sc.min + t * (r.sc.max - r.sc.min));
}

int GeneratorSliders::positionOf(const Row& r, double v) const
{
    if (r.sc.max <= r.sc.min) return 0;
    const double t = (v - r.sc.min) / (r.sc.max - r.sc.min);
    return std::clamp(int(std::round(t * r.positions)), 0, r.positions);
}

GeneratorSliders::Row* GeneratorSliders::row(const QString& param) const
{
    for (const auto& r : m_rows)
        if (q(r->p.name).compare(param, Qt::CaseInsensitive) == 0) return r.get();
    return nullptr;
}

QSlider* GeneratorSliders::slider(const QString& param) const
{
    const Row* r = row(param);
    return r ? r->slider : nullptr;
}
QDoubleSpinBox* GeneratorSliders::numberBox(const QString& param) const
{
    const Row* r = row(param);
    return r ? r->box : nullptr;
}
QWidget* GeneratorSliders::control(const QString& param) const
{
    const Row* r = row(param);
    if (!r) return nullptr;
    if (r->slider) return r->slider;
    if (r->sw) return r->sw;
    if (r->pt[0]) return r->pt[0];
    return r->line;
}

// ---- dragging -------------------------------------------------------------------------------------------------------------

bool GeneratorSliders::beginDrag(const QString& param)
{
    if (!m_trusted) {
        setStatus(m_trust->text());
        return false;
    }
    m_drag.setActions(m_hooks.actions ? m_hooks.actions() : nullptr);
    m_drag.setLiveBelow(m_liveBelow);
    std::string why;
    if (!m_drag.begin(objectId(), param.toStdString(), &why)) {
        setStatus(qtr("Not run: %1.", q(why)));
        return false;
    }
    if (m_hooks.began) m_hooks.began();
    setStatus(m_drag.live() ? qtr("Dragging %1: runs as it moves.", param) : qtr("Dragging %1: runs when you let go (%2).", param, seconds(m_drag.lastSeconds())));
    return true;
}

double GeneratorSliders::dragTo(const QString& param, double value)
{
    Row* r = row(param);
    if (!r || !m_drag.active()) return value;
    const double v = m_drag.move(value);
    m_updating = true;
    r->box->setValue(v);  // the value shows at once, run or not
    if (!r->slider->isSliderDown()) r->slider->setValue(positionOf(*r, v));
    m_updating = false;
    if (m_drag.live()) schedulePump();
    else setStatus(qtr("%1 = %2: runs when you let go (%3).", param, q(dn::actionNumberWord(v)), seconds(m_drag.lastSeconds())));
    return v;
}

void GeneratorSliders::schedulePump()
{
    if (m_pumpQueued) return;
    m_pumpQueued = true;
    // Zero timer: the mouse moves that came while a run was under way are read first, so the newest value runs next.
    QTimer::singleShot(0, this, [this] {
        m_pumpQueued = false;
        pumpNow();
    });
}

void GeneratorSliders::pumpNow()
{
    if (!m_drag.active()) return;
    if (m_drag.pump())
        setStatus(m_drag.live() ? qtr("Live: %1 (%2).", q(dn::actionNumberWord(m_drag.value())), seconds(m_drag.lastSeconds()))
                                : qtr("That run took %1: the rest of this drag runs when you let go.", seconds(m_drag.lastSeconds())));
    if (m_drag.pending()) schedulePump();
}

dn::gen::Drag::Result GeneratorSliders::endDrag()
{
    const gen::Drag::Result r = m_drag.end();
    if (!r.ran) setStatus(r.ok ? qtr("Back where it started: nothing changed.") : qtr("Not run (see the command history)."));
    else if (!r.ok) setStatus(qtr("The run failed (see the command history); the model is as it was."));
    else setStatus(qtr("Kept %1 (%2 runs while dragging): one undo step. %3.", q(dn::actionNumberWord(r.value)), QString::number(r.previews), seconds(m_drag.lastSeconds())));
    const QString keep = statusText();
    refresh();
    setStatus(keep);
    if (r.ran && m_hooks.changed) m_hooks.changed();
    return r;
}

bool GeneratorSliders::commitValue(const QString& param, const QString& typed)
{
    if (m_drag.active()) return false;
    std::string why;
    bool untrusted = false;
    const std::string line = gen::valueLine(m_doc, objectId(), param.toStdString(), typed.toStdString(), &why, &untrusted);
    if (line.empty()) {
        setStatus(qtr("Not run: %1.", q(why)));
        updateValues();
        return false;
    }
    const bool ok = m_hooks.run && m_hooks.run(q(line));
    refresh();
    setStatus(ok ? qtr("Ran: %1 (%2).", q(line), seconds(gen::lastRunSeconds(m_generator.toStdString(), m_runId.toStdString())))
                 : qtr("Not run (see the command history)."));
    if (ok && m_hooks.changed) m_hooks.changed();
    return ok;
}

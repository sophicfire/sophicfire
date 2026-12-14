// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AnnotationStylesPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include "core/AnnotationStyles.h"
#include "core/Dimension.h"
#include "Language.h"

namespace {

QString qs(const ON_wString& w) { return QString::fromWCharArray(static_cast<const wchar_t*>(w), int(w.Length())); }
ON_wString ws(const QString& s) { return ON_wString(qUtf8Printable(s)); }

struct Choice {
    QString label;
    unsigned value;
};
std::vector<Choice> unitChoices() { return {{qtr("Model units, decimal"), unsigned(ON_DimStyle::LengthDisplay::ModelUnits)},
                                            {qtr("Millimeters"), unsigned(ON_DimStyle::LengthDisplay::Millmeters)},
                                            {qtr("Centimeters"), unsigned(ON_DimStyle::LengthDisplay::Centimeters)},
                                            {qtr("Meters"), unsigned(ON_DimStyle::LengthDisplay::Meters)},
                                            {qtr("Inches, decimal"), unsigned(ON_DimStyle::LengthDisplay::InchesDecimal)},
                                            {qtr("Inches, fractional"), unsigned(ON_DimStyle::LengthDisplay::InchesFractional)},
                                            {qtr("Feet, decimal"), unsigned(ON_DimStyle::LengthDisplay::FeetDecimal)},
                                            {qtr("Feet and inches"), unsigned(ON_DimStyle::LengthDisplay::FeetAndInches)}}; }
std::vector<Choice> arrowChoices() { return {{qtr("Solid triangle"), unsigned(ON_Arrowhead::arrow_type::SolidTriangle)},
                                             {qtr("Short triangle"), unsigned(ON_Arrowhead::arrow_type::ShortTriangle)},
                                             {qtr("Long triangle"), unsigned(ON_Arrowhead::arrow_type::LongTriangle)},
                                             {qtr("Open arrow"), unsigned(ON_Arrowhead::arrow_type::OpenArrow)},
                                             {qtr("Dot"), unsigned(ON_Arrowhead::arrow_type::Dot)},
                                             {qtr("Tick"), unsigned(ON_Arrowhead::arrow_type::Tick)},
                                             {qtr("Rectangle"), unsigned(ON_Arrowhead::arrow_type::Rectangle)},
                                             {qtr("None"), unsigned(ON_Arrowhead::arrow_type::None)}}; }
std::vector<Choice> toleranceChoices() { return {{qtr("None"), unsigned(ON_DimStyle::tolerance_format::None)},
                                                 {qtr("Symmetrical"), unsigned(ON_DimStyle::tolerance_format::Symmetrical)},
                                                 {qtr("Deviation"), unsigned(ON_DimStyle::tolerance_format::Deviation)},
                                                 {qtr("Limits"), unsigned(ON_DimStyle::tolerance_format::Limits)}}; }

}  // namespace

AnnotationStylesPanel::AnnotationStylesPanel(dn::Document& doc, Hooks hooks, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    build();
    refresh();
}

void AnnotationStylesPanel::build()
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    auto* title = new QLabel(qtr("Annotation Styles"), this);
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    title->setFont(tf);
    v->addWidget(title);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("styles"));
    m_list->setMaximumHeight(130);
    v->addWidget(m_list);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_filling || row < 0) return;
        const auto list = dn::annotationStyles(m_doc);
        if (row < int(list.size())) m_chosen = list[size_t(row)]->Id();
        showChosen();
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { makeChosenCurrent(); });
    // Two by two, so the words fit the panel's width.
    auto* buttons = new QGridLayout;
    int placed = 0;
    auto button = [&](const QString& text, const QString& tip, auto slot) {
        auto* b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, slot);
        buttons->addWidget(b, placed / 2, placed % 2);
        ++placed;
        return b;
    };
    button(qtr("Set Current"), qtr("Use the chosen style for new annotations"), [this] { makeChosenCurrent(); });
    button(qtr("Copy"), qtr("A copy of the chosen style (DupAnnotationStyle)"), [this] { duplicateChosen(); });
    button(qtr("Delete"), qtr("Delete the chosen style (when no annotation uses it)"), [this] { deleteChosen(); });
    button(qtr("Import…"), qtr("Styles from another 3dm file (ImportAnnotationStyles)"), [this] { importStyles(); });
    v->addLayout(buttons);

    // The selected annotations' own settings.
    auto* own = new QHBoxLayout;
    m_own = new QLabel(this);
    m_own->setWordWrap(true);
    m_reset = new QPushButton(qtr("Reset to style"), this);
    m_reset->setToolTip(qtr("The selected annotations take their style's settings again"));
    connect(m_reset, &QPushButton::clicked, this, [this] { resetSelected(); });
    own->addWidget(m_own, 1);
    own->addWidget(m_reset);
    v->addLayout(own);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_fields = new QWidget(scroll);
    auto* fv = new QVBoxLayout(m_fields);
    fv->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(m_fields);
    v->addWidget(scroll, 1);

    auto group = [&](const QString& name) {
        auto* box = new QGroupBox(name, m_fields);
        auto* form = new QFormLayout(box);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        fv->addWidget(box);
        return form;
    };
    auto number = [&](QFormLayout* form, const QString& label, const char* name, double lo, double hi, int decimals,
                      std::function<void(ON_DimStyle&, double)> set) {
        auto* s = new QDoubleSpinBox(m_fields);
        s->setObjectName(QString::fromLatin1(name));
        s->setRange(lo, hi);
        s->setDecimals(decimals);
        s->setKeyboardTracking(false);  // a change when typing is done, not at every key
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, set, s, name](double value) {
            if (m_filling) return;
            (void)s;
            apply([&](ON_DimStyle& st) { set(st, value); }, name);
        });
        form->addRow(label, s);
        m_byName[QString::fromLatin1(name)] = s;
    };
    auto whole = [&](QFormLayout* form, const QString& label, const char* name, int lo, int hi, std::function<void(ON_DimStyle&, int)> set) {
        auto* s = new QSpinBox(m_fields);
        s->setObjectName(QString::fromLatin1(name));
        s->setRange(lo, hi);
        s->setKeyboardTracking(false);
        connect(s, &QSpinBox::valueChanged, this, [this, set, name](int value) {
            if (m_filling) return;
            apply([&](ON_DimStyle& st) { set(st, value); }, name);
        });
        form->addRow(label, s);
        m_byName[QString::fromLatin1(name)] = s;
    };
    auto choice = [&](QFormLayout* form, const QString& label, const char* name, const std::vector<Choice>& choices,
                      std::function<void(ON_DimStyle&, unsigned)> set) {
        auto* c = new QComboBox(m_fields);
        c->setObjectName(QString::fromLatin1(name));
        for (const Choice& ch : choices) c->addItem(ch.label, ch.value);
        connect(c, &QComboBox::currentIndexChanged, this, [this, set, c, name](int) {
            if (m_filling) return;
            const unsigned value = c->currentData().toUInt();
            apply([&](ON_DimStyle& st) { set(st, value); }, name);
        });
        form->addRow(label, c);
        m_byName[QString::fromLatin1(name)] = c;
    };
    auto text = [&](QFormLayout* form, const QString& label, const char* name, std::function<void(ON_DimStyle&, const QString&)> set) {
        auto* e = new QLineEdit(m_fields);
        e->setObjectName(QString::fromLatin1(name));
        connect(e, &QLineEdit::editingFinished, this, [this, set, e, name] {
            if (m_filling) return;
            const QString value = e->text();
            apply([&](ON_DimStyle& st) { set(st, value); }, name);
        });
        form->addRow(label, e);
        m_byName[QString::fromLatin1(name)] = e;
    };

    QFormLayout* t = group(qtr("Text"));
    {
        // Fonts as installed on this Mac.
        auto* f = new QFontComboBox(m_fields);
        f->setObjectName(QStringLiteral("font"));
        connect(f, &QFontComboBox::currentFontChanged, this, [this](const QFont& font) {
            if (m_filling) return;
            const QString family = font.family();
            apply([&](ON_DimStyle& st) {
                if (const ON_Font* managed = ON_Font::GetManagedFont(static_cast<const wchar_t*>(ws(family)))) st.SetFont(*managed);
            }, "font");
        });
        t->addRow(qtr("Font"), f);
        m_byName[QStringLiteral("font")] = f;
    }
    number(t, qtr("Height"), "textHeight", 0.001, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetTextHeight(v); });
    number(t, qtr("Gap"), "textGap", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetTextGap(v); });
    number(t, qtr("Model space scale"), "dimScale", 0.0001, 1e6, 4, [](ON_DimStyle& s, double v) { s.SetDimScale(v); });

    QFormLayout* d = group(qtr("Dimension number"));
    choice(d, qtr("Unit"), "units", unitChoices(),
           [](ON_DimStyle& s, unsigned v) { s.SetDimensionLengthDisplay(ON_DimStyle::LengthDisplay(v)); });
    whole(d, qtr("Decimal places"), "decimals", 0, 8, [](ON_DimStyle& s, int v) { s.SetLengthResolution(v); });
    whole(d, qtr("Angle decimals"), "angleDecimals", 0, 8, [](ON_DimStyle& s, int v) { s.SetAngleResolution(v); });
    number(d, qtr("Length factor"), "lengthFactor", 1e-6, 1e6, 4, [](ON_DimStyle& s, double v) { s.SetLengthFactor(v); });
    text(d, qtr("Prefix"), "prefix", [](ON_DimStyle& s, const QString& v) { s.SetPrefix(ws(v)); });
    text(d, qtr("Suffix"), "suffix", [](ON_DimStyle& s, const QString& v) { s.SetSuffix(ws(v)); });

    QFormLayout* a = group(qtr("Arrows"));
    choice(a, qtr("First arrow"), "arrow1", arrowChoices(), [](ON_DimStyle& s, unsigned v) { s.SetArrowType1(ON_Arrowhead::arrow_type(v)); });
    choice(a, qtr("Second arrow"), "arrow2", arrowChoices(), [](ON_DimStyle& s, unsigned v) { s.SetArrowType2(ON_Arrowhead::arrow_type(v)); });
    number(a, qtr("Size"), "arrowSize", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetArrowSize(v); });

    QFormLayout* l = group(qtr("Dimension and extension lines"));
    number(l, qtr("Extension offset"), "extOffset", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetExtOffset(v); });
    number(l, qtr("Extension beyond line"), "extExtension", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetExtExtension(v); });
    number(l, qtr("Line beyond extension"), "dimExtension", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetDimExtension(v); });

    QFormLayout* ld = group(qtr("Leaders"));
    choice(ld, qtr("Arrow"), "leaderArrow", arrowChoices(), [](ON_DimStyle& s, unsigned v) { s.SetLeaderArrowType(ON_Arrowhead::arrow_type(v)); });
    number(ld, qtr("Arrow size"), "leaderArrowSize", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetLeaderArrowSize(v); });
    {
        auto* c = new QCheckBox(qtr("Landing"), m_fields);
        c->setObjectName(QStringLiteral("landing"));
        connect(c, &QCheckBox::toggled, this, [this](bool on) {
            if (m_filling) return;
            apply([&](ON_DimStyle& s) { s.SetLeaderHasLanding(on); }, "landing");
        });
        ld->addRow(QString(), c);
        m_byName[QStringLiteral("landing")] = c;
    }
    number(ld, qtr("Landing length"), "landingLength", 0, 1e5, 3, [](ON_DimStyle& s, double v) { s.SetLeaderLandingLength(v); });

    QFormLayout* tol = group(qtr("Tolerance"));
    choice(tol, qtr("Kind"), "tolerance", toleranceChoices(),
           [](ON_DimStyle& s, unsigned v) { s.SetToleranceFormat(ON_DimStyle::tolerance_format(v)); });
    number(tol, qtr("Upper"), "tolUpper", -1e5, 1e5, 4, [](ON_DimStyle& s, double v) { s.SetToleranceUpperValue(v); });
    number(tol, qtr("Lower"), "tolLower", -1e5, 1e5, 4, [](ON_DimStyle& s, double v) { s.SetToleranceLowerValue(v); });
    whole(tol, qtr("Decimal places"), "tolDecimals", 0, 8, [](ON_DimStyle& s, int v) { s.SetToleranceResolution(v); });
    fv->addStretch(1);
}

std::shared_ptr<const ON_DimStyle> AnnotationStylesPanel::chosen() const
{
    for (const auto& s : dn::annotationStyles(m_doc))
        if (s->Id() == m_chosen) return s;
    return nullptr;
}

void AnnotationStylesPanel::refresh()
{
    const auto list = dn::annotationStyles(m_doc);
    std::vector<std::pair<ON_UUID, const void*>> now;
    for (const auto& s : list) now.emplace_back(s->Id(), static_cast<const void*>(s.get()));
    bool chosenThere = false;
    for (const auto& s : list) chosenThere = chosenThere || s->Id() == m_chosen;
    if (!chosenThere) m_chosen = m_doc.currentDimStyleId();
    const bool same = now.size() == m_shown.size() && m_shownCurrent == m_doc.currentDimStyleId() &&
                      std::equal(now.begin(), now.end(), m_shown.begin(), [](const auto& a, const auto& b) { return a.first == b.first && a.second == b.second; });
    if (!same) {
        m_shown = now;
        m_shownCurrent = m_doc.currentDimStyleId();
        m_filling = true;
        m_list->clear();
        int row = -1;
        for (size_t i = 0; i < list.size(); ++i) {
            const bool current = list[i]->Id() == m_doc.currentDimStyleId();
            m_list->addItem((current ? QStringLiteral("✓ ") : QStringLiteral("    ")) + qs(list[i]->Name()));
            if (list[i]->Id() == m_chosen) row = int(i);
        }
        if (row < 0 && !list.empty()) {
            row = 0;
            m_chosen = list.front()->Id();
        }
        m_list->setCurrentRow(row);
        m_filling = false;
        showChosen();
    }
    // The selection's own settings.
    const int own = ownSettingsCount();
    m_own->setText(own == 1 ? qtr("1 selected annotation has settings of its own.")
                   : own ? qtr("%1 selected annotations have settings of their own.", own)
                         : qtr("No selected annotation has settings of its own."));
    m_reset->setEnabled(own > 0);
}

void AnnotationStylesPanel::showChosen()
{
    const auto s = chosen();
    m_fields->setEnabled(bool(s));
    if (!s) return;
    m_filling = true;
    auto setNumber = [&](const char* name, double v) {
        if (auto* w = qobject_cast<QDoubleSpinBox*>(m_byName[QString::fromLatin1(name)])) w->setValue(v);
    };
    auto setWhole = [&](const char* name, int v) {
        if (auto* w = qobject_cast<QSpinBox*>(m_byName[QString::fromLatin1(name)])) w->setValue(v);
    };
    auto setChoice = [&](const char* name, unsigned v) {
        if (auto* w = qobject_cast<QComboBox*>(m_byName[QString::fromLatin1(name)])) w->setCurrentIndex(std::max(0, w->findData(v)));
    };
    auto setText = [&](const char* name, const ON_wString& v) {
        if (auto* w = qobject_cast<QLineEdit*>(m_byName[QString::fromLatin1(name)])) w->setText(qs(v));
    };
    if (auto* f = qobject_cast<QFontComboBox*>(m_byName[QStringLiteral("font")])) {
        QString family = qs(s->Font().FamilyName());
        if (family.isEmpty()) family = qs(s->Font().FontFaceName());
        f->setCurrentFont(QFont(family));
    }
    setNumber("textHeight", s->TextHeight());
    setNumber("textGap", s->TextGap());
    setNumber("dimScale", s->DimScale());
    setChoice("units", unsigned(s->DimensionLengthDisplay()));
    setWhole("decimals", s->LengthResolution());
    setWhole("angleDecimals", s->AngleResolution());
    setNumber("lengthFactor", s->LengthFactor());
    setText("prefix", s->Prefix());
    setText("suffix", s->Suffix());
    setChoice("arrow1", unsigned(s->ArrowType1()));
    setChoice("arrow2", unsigned(s->ArrowType2()));
    setNumber("arrowSize", s->ArrowSize());
    setNumber("extOffset", s->ExtOffset());
    setNumber("extExtension", s->ExtExtension());
    setNumber("dimExtension", s->DimExtension());
    setChoice("leaderArrow", unsigned(s->LeaderArrowType()));
    setNumber("leaderArrowSize", s->LeaderArrowSize());
    if (auto* c = qobject_cast<QCheckBox*>(m_byName[QStringLiteral("landing")])) c->setChecked(s->LeaderHasLanding());
    setNumber("landingLength", s->LeaderLandingLength());
    setChoice("tolerance", unsigned(s->ToleranceFormat()));
    setNumber("tolUpper", s->ToleranceUpperValue());
    setNumber("tolLower", s->ToleranceLowerValue());
    setWhole("tolDecimals", s->ToleranceResolution());
    m_filling = false;
}

void AnnotationStylesPanel::apply(const std::function<void(ON_DimStyle&)>& change, const char* what)
{
    const auto s = chosen();
    if (!s) return;
    ON_DimStyle edited(*s);
    change(edited);
    // One undo step (the annotations using it go back with it, as they are drawn from it).
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("EditAnnotationStyles");
    dn::putAnnotationStyle(m_doc, edited);
    if (own) m_doc.endUndo();
    if (m_hooks.say) m_hooks.say(qtr("Annotation style \"%1\": %2 changed.", qs(edited.Name()), QString::fromLatin1(what)));
}

int AnnotationStylesPanel::rowCount() const { return m_list->count(); }
QString AnnotationStylesPanel::rowText(int row) const { return row >= 0 && row < m_list->count() ? m_list->item(row)->text() : QString(); }
int AnnotationStylesPanel::chosenRow() const { return m_list->currentRow(); }

void AnnotationStylesPanel::chooseRow(int row) { m_list->setCurrentRow(row); }

bool AnnotationStylesPanel::setField(const QString& name, const QVariant& value)
{
    QWidget* w = m_byName.count(name) ? m_byName[name] : nullptr;
    if (auto* s = qobject_cast<QDoubleSpinBox*>(w)) s->setValue(value.toDouble());
    else if (auto* s = qobject_cast<QSpinBox*>(w)) s->setValue(value.toInt());
    else if (auto* f = qobject_cast<QFontComboBox*>(w)) f->setCurrentFont(QFont(value.toString()));
    else if (auto* c = qobject_cast<QComboBox*>(w)) {
        int i = c->findText(value.toString());
        if (i < 0) i = c->findText(qtr(value.toString()));  // the English name in a translated window
        if (i < 0) return false;
        c->setCurrentIndex(i);
    } else if (auto* e = qobject_cast<QLineEdit*>(w)) {
        e->setText(value.toString());
        emit e->editingFinished();
    } else if (auto* c = qobject_cast<QCheckBox*>(w)) c->setChecked(value.toBool());
    else return false;
    return true;
}

QVariant AnnotationStylesPanel::field(const QString& name) const
{
    QWidget* w = m_byName.count(name) ? m_byName.at(name) : nullptr;
    if (auto* s = qobject_cast<QDoubleSpinBox*>(w)) return s->value();
    if (auto* s = qobject_cast<QSpinBox*>(w)) return s->value();
    if (auto* f = qobject_cast<QFontComboBox*>(w)) return f->currentFont().family();
    if (auto* c = qobject_cast<QComboBox*>(w)) return c->currentText();
    if (auto* e = qobject_cast<QLineEdit*>(w)) return e->text();
    if (auto* c = qobject_cast<QCheckBox*>(w)) return c->isChecked();
    return {};
}

void AnnotationStylesPanel::duplicateChosen()
{
    const auto s = chosen();
    if (!s) return;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("DupAnnotationStyle");
    m_chosen = dn::duplicateAnnotationStyle(m_doc, *s);
    if (own) m_doc.endUndo();
    refresh();
}

void AnnotationStylesPanel::deleteChosen()
{
    const auto s = chosen();
    if (!s) return;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Delete annotation style");
    const bool ok = dn::deleteAnnotationStyle(m_doc, s->Id());
    if (own) m_doc.endUndo();
    if (!ok && m_hooks.say)
        m_hooks.say(qtr("\"%1\" is kept: annotations use it (SelAnnotationStyle selects them), or it is the last style.", qs(s->Name())));
}

void AnnotationStylesPanel::makeChosenCurrent()
{
    if (const auto s = chosen()) {
        m_doc.setCurrentDimStyle(s->Id());
        if (m_hooks.say) m_hooks.say(qtr("New annotations use \"%1\".", qs(s->Name())));
    }
}

void AnnotationStylesPanel::importStyles()
{
    const QString path = m_hooks.askFile ? m_hooks.askFile() : QString();
    if (path.isEmpty()) return;
    if (m_hooks.run) m_hooks.run(QStringLiteral("ImportAnnotationStyles"), QStringLiteral("\"%1\"").arg(path));
}

int AnnotationStylesPanel::ownSettingsCount() const
{
    int n = 0;
    for (dn::ObjectId id : m_doc.selected())
        if (const dn::Object* o = m_doc.find(id); o && o->geometry && dn::hasOwnSettings(*o->geometry)) ++n;
    return n;
}

void AnnotationStylesPanel::resetSelected()
{
    std::vector<dn::ObjectId> ids;
    for (dn::ObjectId id : m_doc.selected())
        if (const dn::Object* o = m_doc.find(id); o && o->geometry && dn::hasOwnSettings(*o->geometry)) ids.push_back(id);
    if (ids.empty()) return;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Reset to style");
    for (dn::ObjectId id : ids) {
        const dn::Object* o = m_doc.find(id);
        std::unique_ptr<ON_Geometry> g(static_cast<ON_Geometry*>(o->geometry->Duplicate()));
        if (auto* a = ON_Annotation::Cast(g.get())) a->ClearOverrideDimensionStyle();
        m_doc.replace(id, *g);
    }
    if (own) m_doc.endUndo();
    m_doc.setSelection(ids);
    if (m_hooks.say) m_hooks.say(qtr("%1 annotation(s) back to their style.", ids.size()));
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DocumentPropertiesDialog.h"

#include <QButtonGroup>
#include <algorithm>
#include <cmath>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Units.h"

namespace {
QDoubleSpinBox* number(const char* name, double lo, double hi, int decimals, double value)
{
    auto* s = new QDoubleSpinBox;
    s->setObjectName(QString::fromLatin1(name));
    s->setRange(lo, hi);
    s->setDecimals(decimals);
    s->setValue(value);
    return s;
}

QWidget* pageWith(const char* name, QLayout*& layout, bool form = true)
{
    auto* w = new QWidget;
    w->setObjectName(QString::fromLatin1(name));
    layout = form ? static_cast<QLayout*>(new QFormLayout(w)) : static_cast<QLayout*>(new QVBoxLayout(w));
    return w;
}
}  // namespace

DocumentPropertiesDialog::DocumentPropertiesDialog(const dn::DocSettings& s, QWidget* parent) : QDialog(parent), m_original(s)
{
    setWindowTitle(qtr("Document Settings"));
    setObjectName(QStringLiteral("documentProperties"));
    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("pageList"));
    m_list->setFixedWidth(150);
    m_stack = new QStackedWidget;
    const dn::DocExtras& e = s.extras;
    QLayout* l = nullptr;

    // Units: the model's units, its tolerances and how distances are shown.
    {
        QWidget* page = pageWith("Units", l);
        auto* f = static_cast<QFormLayout*>(l);
        m_units = new QComboBox;
        m_units->setObjectName(QStringLiteral("units"));
        auto units = dn::offeredUnits();
        if (std::find(units.begin(), units.end(), s.units) == units.end()) units.push_back(s.units);
        for (ON::LengthUnitSystem u : units)
            m_units->addItem(QString::fromStdString(dn::unitsName(u)), int(static_cast<unsigned char>(u)));
        m_units->setCurrentIndex(m_units->findData(int(static_cast<unsigned char>(s.units))));
        f->addRow(qtr("Model units"), m_units);
        m_absTol = number("absoluteTolerance", 1e-8, 100, 8, s.absoluteTolerance);
        f->addRow(qtr("Absolute tolerance"), m_absTol);
        m_angleTol = number("angleTolerance", 0.001, 45, 3, e.angleTolerance);
        m_angleTol->setSuffix(QStringLiteral("°"));
        f->addRow(qtr("Angle tolerance"), m_angleTol);
        m_distance = new QComboBox;
        m_distance->setObjectName(QStringLiteral("distanceDisplay"));
        m_distance->addItem(qtr("Decimal"), 0);
        m_distance->addItem(qtr("Fractional"), 1);
        m_distance->addItem(qtr("Feet & Inches"), 2);
        m_distance->setCurrentIndex(std::clamp(e.distanceDisplay, 0, 2));
        f->addRow(qtr("Distance display"), m_distance);
        m_precision = new QSpinBox;
        m_precision->setObjectName(QStringLiteral("displayPrecision"));
        m_precision->setRange(0, 7);
        m_precision->setValue(e.displayPrecision);
        f->addRow(qtr("Display precision"), m_precision);
        m_sample = new QLabel;
        m_sample->setObjectName(QStringLiteral("sample"));
        f->addRow(qtr("Shown as"), m_sample);
        connect(m_distance, &QComboBox::currentIndexChanged, this, [this] { updateSample(); });
        connect(m_precision, &QSpinBox::valueChanged, this, [this] { updateSample(); });
        addPage(page, qtr("Units"));
    }
    // Mesh: how finely surfaces are cut into triangles for the shaded views (the surfaces stay exact).
    {
        QWidget* page = pageWith("Mesh", l);
        auto* f = static_cast<QFormLayout*>(l);
        m_coarse = new QRadioButton(qtr("Coarse (faster)"));
        m_coarse->setObjectName(QStringLiteral("coarse"));
        m_smooth = new QRadioButton(qtr("Smooth"));
        m_smooth->setObjectName(QStringLiteral("smooth"));
        m_custom = new QRadioButton(qtr("Custom"));
        m_custom->setObjectName(QStringLiteral("custom"));
        auto* group = new QButtonGroup(page);
        for (QRadioButton* r : {m_coarse, m_smooth, m_custom}) {
            group->addButton(r);
            f->addRow(QString(), r);
            connect(r, &QRadioButton::toggled, this, [this] { updateEnabled(); });
        }
        (e.mesh.style == dn::MeshPrecision::Coarse ? m_coarse : e.mesh.style == dn::MeshPrecision::Custom ? m_custom : m_smooth)
            ->setChecked(true);
        m_maxAngle = number("maxAngle", 0.5, 90, 1, e.mesh.maxAngle);
        m_maxAngle->setSuffix(QStringLiteral("°"));
        f->addRow(qtr("Largest angle between normals"), m_maxAngle);
        m_maxDeviation = number("maxDeviation", 0, 1e6, 4, e.mesh.maxDeviation);
        m_maxDeviation->setSpecialValueText(qtr("By the object's size"));
        f->addRow(qtr("Largest distance from the surface"), m_maxDeviation);
        m_maxEdge = number("maxEdge", 0, 1e6, 4, e.mesh.maxEdge);
        m_maxEdge->setSpecialValueText(qtr("No limit"));
        f->addRow(qtr("Longest edge"), m_maxEdge);
        m_minEdge = number("minEdge", 0, 1e6, 4, e.mesh.minEdge);
        m_minEdge->setSpecialValueText(qtr("No limit"));
        f->addRow(qtr("Shortest edge"), m_minEdge);
        auto* note = new QLabel(qtr("Only the shaded display changes; the surfaces stay exact. Mesh and Export have their own settings."));
        note->setWordWrap(true);
        f->addRow(QString(), note);
        addPage(page, qtr("Mesh"));
    }
    // Annotation: whether the annotation styles' scales apply in model space and on page layouts.
    {
        QWidget* page = pageWith("Annotation", l);
        auto* f = static_cast<QFormLayout*>(l);
        m_modelScaling = new QCheckBox(qtr("Scale annotations in model space by their style's model space scale"));
        m_modelScaling->setObjectName(QStringLiteral("modelSpaceScaling"));
        m_modelScaling->setChecked(s.modelSpaceScaling);
        f->addRow(QString(), m_modelScaling);
        m_layoutScaling = new QCheckBox(qtr("Scale annotations in details on page layouts"));
        m_layoutScaling->setObjectName(QStringLiteral("layoutSpaceScaling"));
        m_layoutScaling->setChecked(e.layoutSpaceScaling);
        f->addRow(QString(), m_layoutScaling);
        addPage(page, qtr("Annotation"));
    }
    // Linetypes: the dashes' scale in the model and on page layouts (the linetypes themselves: the Linetypes panel).
    {
        QWidget* page = pageWith("Linetypes", l);
        auto* f = static_cast<QFormLayout*>(l);
        m_linetypeScale = number("linetypeScale", 0.001, 1000, 3, s.linetypeScale);
        f->addRow(qtr("Model linetype scale"), m_linetypeScale);
        m_pageLinetypeScale = number("pageLinetypeScale", 0.001, 1000, 3, e.pageLinetypeScale);
        f->addRow(qtr("Page layout linetype scale"), m_pageLinetypeScale);
        auto* note = new QLabel(qtr("The linetypes themselves are in the Linetypes panel."));
        note->setWordWrap(true);
        f->addRow(QString(), note);
        addPage(page, qtr("Linetypes"));
    }
    // Notes: the file's notes (the Notes panel shows the same).
    {
        QWidget* page = pageWith("Notes", l, false);
        auto* v = static_cast<QVBoxLayout*>(l);
        m_notes = new QPlainTextEdit(QString::fromStdString(s.notes));
        m_notes->setObjectName(QStringLiteral("notes"));
        v->addWidget(m_notes, 1);
        m_notesOnOpen = new QCheckBox(qtr("Show the notes when the file opens"));
        m_notesOnOpen->setObjectName(QStringLiteral("notesOnOpen"));
        m_notesOnOpen->setChecked(s.notesOnOpen);
        v->addWidget(m_notesOnOpen);
        addPage(page, qtr("Notes"));
    }
    // Location: where on earth the model is, and which way is north (Shadows' sun follows it).
    {
        QWidget* page = pageWith("Location", l);
        auto* f = static_cast<QFormLayout*>(l);
        m_locationSet = new QCheckBox(qtr("The model has a place on earth"));
        m_locationSet->setObjectName(QStringLiteral("locationSet"));
        m_locationSet->setChecked(e.location.set);
        f->addRow(QString(), m_locationSet);
        m_latitude = number("latitude", -90, 90, 6, e.location.latitude);
        m_latitude->setSuffix(QStringLiteral("°"));
        f->addRow(qtr("Latitude (north +)"), m_latitude);
        m_longitude = number("longitude", -180, 180, 6, e.location.longitude);
        m_longitude->setSuffix(QStringLiteral("°"));
        f->addRow(qtr("Longitude (east +)"), m_longitude);
        m_elevation = number("elevation", -11000, 9000, 2, e.location.elevation);
        m_elevation->setSuffix(QStringLiteral(" m"));
        f->addRow(qtr("Elevation"), m_elevation);
        m_north = number("north", -360, 360, 2, e.location.north);
        m_north->setSuffix(QStringLiteral("°"));
        f->addRow(qtr("North, from the x axis"), m_north);
        connect(m_locationSet, &QCheckBox::toggled, this, [this] { updateEnabled(); });
        auto* note = new QLabel(qtr("Shadows takes the sun's place from here."));
        note->setWordWrap(true);
        f->addRow(QString(), note);
        addPage(page, qtr("Location"));
    }

    connect(m_list, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_list->setCurrentRow(0);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &DocumentPropertiesDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* top = new QHBoxLayout;
    top->addWidget(m_list);
    top->addWidget(m_stack, 1);
    auto* box = new QVBoxLayout(this);
    box->addLayout(top, 1);
    box->addWidget(buttons);
    updateEnabled();
    updateSample();
    resize(640, 420);
}

void DocumentPropertiesDialog::addPage(QWidget* page, const QString& title)
{
    m_stack->addWidget(page);
    auto* item = new QListWidgetItem(title, m_list);
    item->setData(Qt::UserRole, page->objectName());
}

bool DocumentPropertiesDialog::showPage(const QString& name)
{
    for (int i = 0; i < m_stack->count(); ++i)
        if (m_stack->widget(i)->objectName().compare(name, Qt::CaseInsensitive) == 0) {
            m_list->setCurrentRow(i);
            return true;
        }
    return false;
}

QString DocumentPropertiesDialog::currentPage() const
{
    return m_stack->currentWidget() ? m_stack->currentWidget()->objectName() : QString();
}

void DocumentPropertiesDialog::updateEnabled()
{
    if (!m_minEdge || !m_north) return;  // still being built (a radio button set while the page is made)
    const bool custom = m_custom->isChecked();
    for (QWidget* w : {static_cast<QWidget*>(m_maxAngle), static_cast<QWidget*>(m_maxDeviation), static_cast<QWidget*>(m_maxEdge),
                       static_cast<QWidget*>(m_minEdge)})
        w->setEnabled(custom);
    const bool place = m_locationSet->isChecked();
    for (QWidget* w : {m_latitude, m_longitude, m_elevation, m_north}) w->setEnabled(place);
}

void DocumentPropertiesDialog::updateSample()
{
    dn::DocExtras e;
    e.distanceDisplay = m_distance->currentData().toInt();
    e.displayPrecision = m_precision->value();
    m_sample->setText(QString::fromStdString(dn::formatDistance(e, e.distanceDisplay == 2 ? 30.5 : 12.34567)));
}

dn::DocSettings DocumentPropertiesDialog::settings() const
{
    dn::DocSettings s = m_original;
    s.units = ON::LengthUnitSystemFromUnsigned(unsigned(m_units->currentData().toInt()));
    s.absoluteTolerance = m_absTol->value();
    s.extras.angleTolerance = m_angleTol->value();
    s.extras.distanceDisplay = m_distance->currentData().toInt();
    s.extras.displayPrecision = m_precision->value();
    s.extras.mesh.style = m_coarse->isChecked()   ? dn::MeshPrecision::Coarse
                          : m_custom->isChecked() ? dn::MeshPrecision::Custom
                                                  : dn::MeshPrecision::Smooth;
    s.extras.mesh.maxAngle = m_maxAngle->value();
    s.extras.mesh.maxDeviation = m_maxDeviation->value();
    s.extras.mesh.maxEdge = m_maxEdge->value();
    s.extras.mesh.minEdge = m_minEdge->value();
    s.modelSpaceScaling = m_modelScaling->isChecked();
    s.extras.layoutSpaceScaling = m_layoutScaling->isChecked();
    s.linetypeScale = m_linetypeScale->value();
    s.extras.pageLinetypeScale = m_pageLinetypeScale->value();
    s.notes = m_notes->toPlainText().toStdString();
    s.notesOnOpen = m_notesOnOpen->isChecked();
    s.extras.location.set = m_locationSet->isChecked();
    s.extras.location.latitude = m_latitude->value();
    s.extras.location.longitude = m_longitude->value();
    s.extras.location.elevation = m_elevation->value();
    s.extras.location.north = m_north->value();
    // A spin box shows fewer places than the value has: an untouched field keeps the value exactly.
    auto keep = [](double now, double was, int decimals) { return std::fabs(now - was) < 0.5 * std::pow(10.0, -decimals) ? was : now; };
    s.absoluteTolerance = keep(s.absoluteTolerance, m_original.absoluteTolerance, m_absTol->decimals());
    s.extras.angleTolerance = keep(s.extras.angleTolerance, m_original.extras.angleTolerance, m_angleTol->decimals());
    s.linetypeScale = keep(s.linetypeScale, m_original.linetypeScale, m_linetypeScale->decimals());
    s.extras.pageLinetypeScale = keep(s.extras.pageLinetypeScale, m_original.extras.pageLinetypeScale, m_pageLinetypeScale->decimals());
    return s;
}

void DocumentPropertiesDialog::accept()
{
    if (m_apply && !m_apply(settings())) return;
    QDialog::accept();
}

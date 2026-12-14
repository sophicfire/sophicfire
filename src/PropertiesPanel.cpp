// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PropertiesPanel.h"

#include <QCheckBox>
#include <QGuiApplication>
#include <QPainterPath>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QCursor>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <map>
#include <set>

#include "LinetypeLook.h"
#include "Language.h"
#include "core/Annotation.h"
#include "core/Dimension.h"
#include "core/Generators.h"  // card CODEGEN
#include "core/History.h"    // card 62A: where the object came from
#include "core/Jewelry.h"
#include "core/Modifiers.h"  // card 62A
#include "core/Pattern.h"    // card 63A

namespace {

QString varies() { return qtr("(varies)"); }

// Card MOD-EDGES: what a Fillet or Chamfer layer with no edges asks the person to do (the core's problem text is for the
// AI client: "names from list_edges").
QString pickHint(const dn::Modifier& m)
{
    return m.kind == dn::ModKind::Chamfer ? qtr("Pick the edges to chamfer: click Pick… and click them in the view.")
                                          : qtr("Pick the edges to round: click Pick… and click them in the view.");
}

QIcon swatch(const ON_Color& c)
{
    QPixmap pm(14, 14);
    pm.fill(QColor(c.Red(), c.Green(), c.Blue()));
    QPainter p(&pm);
    p.setPen(QColor(60, 60, 60));
    p.drawRect(0, 0, 13, 13);
    return QIcon(pm);
}

// What an object is, in a word or two.
// The kind in English, untranslated (card 58F: its plural is looked up by it).
const char* kindWord(const ON_Geometry& g)
{
    if (const auto* c = ON_Curve::Cast(&g)) return c->IsClosed() ? "Closed curve" : "Curve";
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (b->m_F.Count() == 1) return b->IsSolid() ? "Solid" : "Surface";
        return b->IsSolid() ? "Solid" : "Polysurface";
    }
    if (ON_Mesh::Cast(&g)) return "Mesh";
    if (ON_SubD::Cast(&g)) return "SubD";
    if (ON_Point::Cast(&g)) return "Point";
    if (ON_PointCloud::Cast(&g)) return "Point cloud";
    if (ON_InstanceRef::Cast(&g)) return "Block instance";
    if (ON_Text::Cast(&g)) return "Text";
    if (ON_Leader::Cast(&g)) return "Leader";
    if (ON_TextDot::Cast(&g)) return "Text dot";
    if (ON_Hatch::Cast(&g)) return "Hatch";
    if (dn::isShownDimension(g)) return "Dimension";
    return "Other object";
}

QString kindOf(const ON_Geometry& g) { return qtr(kindWord(g)); }

}  // namespace

// Card 58F: "4 objects (4 block instances)", not "(4 other object)": how many of a kind, its word in the plural.
QString kindCount(const char* kind, int n)
{
    static const std::map<std::string, const char*> plural = {
        {"Closed curve", "%1 closed curves"}, {"Curve", "%1 curves"},         {"Solid", "%1 solids"},
        {"Surface", "%1 surfaces"},           {"Polysurface", "%1 polysurfaces"}, {"Mesh", "%1 meshes"},
        {"SubD", "%1 SubDs"},                 {"Point", "%1 points"},         {"Point cloud", "%1 point clouds"},
        {"Block instance", "%1 block instances"}, {"Text", "%1 texts"},       {"Leader", "%1 leaders"},
        {"Text dot", "%1 text dots"},         {"Hatch", "%1 hatches"},        {"Dimension", "%1 dimensions"},
        {"Other object", "%1 other objects"},
    };
    static const std::map<std::string, const char*> single = {
        {"Closed curve", "%1 closed curve"}, {"Curve", "%1 curve"},         {"Solid", "%1 solid"},
        {"Surface", "%1 surface"},           {"Polysurface", "%1 polysurface"}, {"Mesh", "%1 mesh"},
        {"SubD", "%1 SubD"},                 {"Point", "%1 point"},         {"Point cloud", "%1 point cloud"},
        {"Block instance", "%1 block instance"}, {"Text", "%1 text"},       {"Leader", "%1 leader"},
        {"Text dot", "%1 text dot"},         {"Hatch", "%1 hatch"},         {"Dimension", "%1 dimension"},
        {"Other object", "%1 other object"},
    };
    const auto& table = n == 1 ? single : plural;
    const auto it = table.find(kind);
    return it != table.end() ? qtr(it->second, n) : QStringLiteral("%1 %2").arg(n).arg(qtr(kind));
}

namespace {

double lengthOf(const ON_Curve& c)
{
    double len = 0;
    const ON_Interval d = c.Domain();
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 512; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(i / 512.0));
        len += p.DistanceTo(prev);
        prev = p;
    }
    return len;
}

QString number(double v) { return QString::number(v, 'f', 3); }

// What the geometry is like (one object).
QString detailOf(const ON_Geometry& g)
{
    QStringList lines;
    if (const auto* c = ON_Curve::Cast(&g)) {
        lines << qtr("Length: %1", number(lengthOf(*c)));
        ON_NurbsCurve n;
        if (c->GetNurbForm(n)) lines << qtr("Degree: %1", n.Degree()) << qtr("Control points: %1", n.CVCount());
    } else if (const auto* b = ON_Brep::Cast(&g)) {
        if (b->m_F.Count() == 1) {
            ON_NurbsSurface ns;
            if (b->m_F[0].SurfaceOf() && b->m_F[0].SurfaceOf()->GetNurbForm(ns))
                lines << qtr("Degree: U %1, V %2", ns.Degree(0), ns.Degree(1))
                      << qtr("Control points: U %1, V %2", ns.CVCount(0), ns.CVCount(1));
            lines << (b->m_F[0].LoopCount() > 1 || !b->FaceIsSurface(0) ? qtr("Trimmed") : qtr("Untrimmed"));
        } else {
            lines << qtr("Faces: %1", b->m_F.Count());
        }
        lines << (b->IsSolid() ? qtr("Closed") : qtrAs("not closed", "Open"));
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        lines << qtr("Vertices: %1", m->VertexCount()) << qtr("Faces: %1", m->FaceCount());
    } else if (const auto* p = ON_Point::Cast(&g)) {
        lines << qtr("At: %1, %2, %3", number(p->point.x), number(p->point.y), number(p->point.z));
    } else if (const auto* c = ON_PointCloud::Cast(&g)) {
        lines << qtr("Points: %1", c->m_P.Count()) << (c->HasPointColors() ? qtr("With colours") : qtr("No colours"));
    } else if (dn::isTextAnnotation(g)) {
        lines << qtr("Text: %1", QString::fromStdString(dn::annotationText(g)));
    }
    return lines.join('\n');
}

// Card 62A: an eye, open (the layer works) or shut (passed over).
QIcon eyeIcon(bool open)
{
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor(70, 70, 70), 2.2);
    p.setPen(pen);
    QPainterPath eye;
    eye.moveTo(3, 16);
    eye.quadTo(16, 4, 29, 16);
    eye.quadTo(16, 28, 3, 16);
    if (open) {
        p.drawPath(eye);
        p.setBrush(QColor(70, 70, 70));
        p.drawEllipse(QPointF(16, 16), 4.2, 4.2);
    } else {
        QPainterPath lid;
        lid.moveTo(3, 15);
        lid.quadTo(16, 26, 29, 15);
        p.drawPath(lid);
        for (int x : {9, 16, 23}) p.drawLine(QPointF(x, 21.5 + (x == 16 ? 1 : 0)), QPointF(x + (x - 16) * 0.2, 25.5));
    }
    return QIcon(pm);
}

QString words(const std::string& s) { return QString::fromStdString(s); }

}  // namespace

PropertiesPanel::PropertiesPanel(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_say(std::move(say))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 6, 8, 6);
    auto* title = new QLabel(qtr("Properties"), this);
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    title->setFont(tf);
    v->addWidget(title);
    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    m_type = new QLabel(this);
    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(qtr("(no name)"));
    m_layer = new QComboBox(this);
    m_color = new QToolButton(this);
    m_color->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_linetype = new QToolButton(this);
    m_linetype->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_linetype->setIconSize(QSize(40, 12));
    // Print width and colour (docs/commands/files_print.md): what Print draws the object with.
    m_printWidth = new QComboBox(this);
    m_printWidth->setObjectName(QStringLiteral("PrintWidth"));
    m_printWidth->setEditable(true);
    m_printWidth->addItem(qtr("ByLayer"), 0.0);
    m_printWidth->addItem(qtr("No print"), -1.0);
    for (double w : {0.1, 0.13, 0.18, 0.25, 0.35, 0.5, 0.7, 1.0, 1.4, 2.0}) m_printWidth->addItem(QStringLiteral("%1 mm").arg(w), w);
    m_printColor = new QToolButton(this);
    m_printColor->setObjectName(QStringLiteral("PrintColor"));
    m_printColor->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    // Its own display mesh (docs/commands/render_leftovers.md, RenderMeshProperties): surfaces and polysurfaces.
    m_mesh = new QComboBox(this);
    m_mesh->setObjectName(QStringLiteral("DisplayMesh"));
    m_mesh->addItem(qtr("By file"), -1);
    m_mesh->addItem(qtr("Coarse"), int(dn::MeshPrecision::Coarse));
    m_mesh->addItem(qtr("Smooth"), int(dn::MeshPrecision::Smooth));
    m_mesh->addItem(qtr("Custom"), int(dn::MeshPrecision::Custom));
    m_mesh->setToolTip(qtr("How finely the selected surfaces are meshed for display; RenderMeshProperties sets the custom values"));
    m_geometry = new QLabel(this);
    m_geometry->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(qtr("Type"), m_type);
    form->addRow(qtr("Name"), m_name);
    form->addRow(qtr("Layer"), m_layer);
    form->addRow(qtr("Display color"), m_color);
    form->addRow(qtr("Linetype"), m_linetype);
    form->addRow(qtr("Print width"), m_printWidth);
    form->addRow(qtr("Print color"), m_printColor);
    form->addRow(qtr("Display mesh"), m_mesh);
    form->addRow(qtr("Geometry"), m_geometry);
    // Jewelry card: a gem's cut, size and proportions (shown for one gem).
    m_gem = new QLineEdit(this);
    m_gem->setObjectName(QStringLiteral("Gem"));
    m_gem->setToolTip(qtr("Type a new size or proportions (for example \"Size=6\" or \"Cut=Oval Table=60%\") and press Return"));
    form->addRow(qtr("Gem"), m_gem);
    form->setRowVisible(m_gem, false);
    m_form = form;
    v->addLayout(form);

    // ---- card 63A: a pattern piece's properties, segments and seams.
    m_patternBox = new QWidget(this);
    m_patternBox->setObjectName(QStringLiteral("PatternPiece"));
    {
        auto* pv = new QVBoxLayout(m_patternBox);
        pv->setContentsMargins(0, 4, 0, 0);
        auto* t = new QLabel(qtr("Pattern piece"), m_patternBox);
        QFont pf = t->font();
        pf.setBold(true);
        t->setFont(pf);
        pv->addWidget(t);
        auto* pform = new QFormLayout;
        pform->setLabelAlignment(Qt::AlignRight);
        m_pieceName = new QLineEdit(m_patternBox);
        m_pieceName->setObjectName(QStringLiteral("PieceName"));
        m_pieceKind = new QComboBox(m_patternBox);
        m_pieceKind->setObjectName(QStringLiteral("PieceKind"));
        m_pieceKind->addItem(qtr("Cloth"));
        m_pieceKind->addItem(qtr("Rigid"));
        m_pieceKind->setToolTip(qtr("Rigid: a frame the cloth hangs on (it moves only as a whole)"));
        auto spin = [&](const char* name, double lo, double hi, double step, int decimals, const QString& tip) {
            auto* b = new QDoubleSpinBox(m_patternBox);
            b->setObjectName(QLatin1String(name));
            b->setRange(lo, hi);
            b->setSingleStep(step);
            b->setDecimals(decimals);
            b->setKeyboardTracking(false);
            b->setToolTip(tip);
            return b;
        };
        m_pieceShrink = spin("PieceShrink", 0.6, 1.4, 0.01, 2, qtr("Below 1 the cloth shrinks, above 1 it grows (its rest lengths times this)"));
        m_pieceForce = spin("PieceForce", -800, 800, 10, 0, qtr("Up (+) or down (-)"));
        m_pieceThickness = spin("PieceThickness", 0, 1e6, 0.1, 3, qtr("The cloth's thickness, for the result's shell"));
        m_pieceColor = new QToolButton(m_patternBox);
        m_pieceColor->setObjectName(QStringLiteral("PieceColor"));
        m_pieceColor->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_pieceGrain = new QLineEdit(m_patternBox);
        m_pieceGrain->setObjectName(QStringLiteral("PieceGrain"));
        m_pieceGrain->setPlaceholderText(qtr("auto (the long side)"));
        m_pieceGrain->setToolTip(qtr("The grain line's angle in degrees; empty: along the long side"));
        m_pieceParts = new QLabel(m_patternBox);
        m_pieceParts->setObjectName(QStringLiteral("PieceParts"));
        m_pieceParts->setWordWrap(true);
        m_pieceParts->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pform->addRow(qtr("Name"), m_pieceName);
        pform->addRow(qtr("Kind"), m_pieceKind);
        pform->addRow(qtr("Shrink / grow"), m_pieceShrink);
        pform->addRow(qtr("Up / down force"), m_pieceForce);
        pform->addRow(qtr("Color"), m_pieceColor);
        pform->addRow(qtr("Thickness"), m_pieceThickness);
        pform->addRow(qtr("Grain line"), m_pieceGrain);
        pv->addLayout(pform);
        pv->addWidget(m_pieceParts);
        connect(m_pieceName, &QLineEdit::editingFinished, this, [this] {
            if (!m_building && m_pieceName->isModified()) setPieceName(m_pieceName->text());
            m_pieceName->setModified(false);
        });
        connect(m_pieceKind, qOverload<int>(&QComboBox::activated), this, [this](int row) { setPieceKind(row == 1); });
        connect(m_pieceShrink, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v) {
            if (!m_building) setPieceShrink(v);
        });
        connect(m_pieceForce, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v) {
            if (!m_building) setPieceForce(v);
        });
        connect(m_pieceThickness, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v) {
            if (!m_building) setPieceThickness(v);
        });
        connect(m_pieceColor, &QToolButton::clicked, this, [this] {
            const dn::Object* o = patternObject();
            if (!o) return;
            const ON_Color s = o->pattern->color;
            const QColor c = QColorDialog::getColor(QColor(s.Red(), s.Green(), s.Blue()), this, qtr("Pattern piece colour"));
            if (c.isValid()) setPieceColor(ON_Color(c.red(), c.green(), c.blue()));
        });
        connect(m_pieceGrain, &QLineEdit::editingFinished, this, [this] {
            if (m_building || !m_pieceGrain->isModified()) return;
            m_pieceGrain->setModified(false);
            const QString t = m_pieceGrain->text().trimmed();
            bool ok = false;
            const double d = t.toDouble(&ok);
            if (t.isEmpty() || t.compare(QStringLiteral("auto"), Qt::CaseInsensitive) == 0) setPieceGrain(std::nullopt);
            else if (ok) setPieceGrain(d);
            else refreshPattern();
        });
    }
    m_patternBox->setVisible(false);
    v->addWidget(m_patternBox);

    // ---- card 62A: where it came from (other objects), then its own modifier stack.
    m_from = new QLabel(this);
    m_from->setObjectName(QStringLiteral("FromObjects"));
    m_from->setWordWrap(true);
    m_from->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_from);
    // ---- card CODEGEN: a code generator's object: its parameters, typed over to run it again.
    m_genBox = new QWidget(this);
    m_genBox->setObjectName(QStringLiteral("GeneratorValues"));
    auto* gv = new QVBoxLayout(m_genBox);
    gv->setContentsMargins(0, 4, 0, 0);
    m_genTitle = new QLabel(m_genBox);
    m_genTitle->setWordWrap(true);
    gv->addWidget(m_genTitle);
    m_genSliders = new GeneratorSliders(m_doc, {}, m_genBox);  // card GENSLIDER: the panel's own controls
    m_genSliders->setTitleShown(false);
    gv->addWidget(m_genSliders);
    m_genBox->setVisible(false);
    v->addWidget(m_genBox);
    m_modBox = new QWidget(this);
    m_modBox->setObjectName(QStringLiteral("Modifiers"));
    auto* mv = new QVBoxLayout(m_modBox);
    mv->setContentsMargins(0, 4, 0, 0);
    auto* head = new QHBoxLayout;
    auto* modTitle = new QLabel(qtr("Modifiers"), m_modBox);
    QFont mf = modTitle->font();
    mf.setBold(true);
    modTitle->setFont(mf);
    auto tool = [&](const QString& text, const QString& tip) {
        auto* b = new QToolButton(m_modBox);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        head->addWidget(b);
        return b;
    };
    m_modAdd = tool(qtr("Add"), qtr("Add a modifier on top of the stack"));
    m_modAdd->setPopupMode(QToolButton::InstantPopup);
    auto* addMenu = new QMenu(m_modAdd);
    for (const dn::ModKindSpec& k : dn::modifierKinds()) {
        QAction* a = addMenu->addAction(qtr(k.name));
        a->setToolTip(words(k.about));
        a->setEnabled(k.done);
        const int kind = int(k.kind);
        connect(a, &QAction::triggered, this, [this, kind] { addModifier(kind); });
    }
    m_modAdd->setMenu(addMenu);
    m_modRemove = tool(qtr("Remove"), qtr("Take the chosen modifier off"));
    m_modCollapse = tool(qtr("Collapse"), qtr("Bake the chosen modifier and those before it into the base (Shift: the whole stack)"));
    m_modBase = tool(qtr("Edit base"), qtr("Show the base instead of the result: commands then change the base"));
    m_modBase->setCheckable(true);
    head->addStretch(1);
    mv->addWidget(modTitle);  // the title on its own line, the buttons under it (the panel is narrow)
    mv->addLayout(head);
    m_mods = new QListWidget(m_modBox);
    m_mods->setObjectName(QStringLiteral("ModifierList"));
    m_mods->setDragDropMode(QAbstractItemView::InternalMove);
    m_mods->setDefaultDropAction(Qt::MoveAction);
    m_mods->setSelectionMode(QAbstractItemView::SingleSelection);
    m_mods->setMaximumHeight(150);
    m_mods->setIconSize(QSize(16, 16));
    m_mods->setToolTip(qtr("Applied from the top down. Drag a row to reorder; click its eye to turn it off or on"));
    mv->addWidget(m_mods);
    m_paramBox = new QWidget(m_modBox);
    m_paramBox->setObjectName(QStringLiteral("ModifierValues"));
    m_params = new QGridLayout(m_paramBox);
    m_params->setContentsMargins(0, 0, 0, 0);
    m_params->setColumnStretch(1, 1);
    mv->addWidget(m_paramBox);
    v->addWidget(m_modBox);
    v->addStretch(1);
    connect(m_mods, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_building) return;
        const dn::Object* o = stackObject();
        m_layerId = o && o->modifiers && row >= 0 && row < int(o->modifiers->layers.size()) ? o->modifiers->layers[size_t(row)].id : std::string();
        rebuildModifierValues();
    });
    // The eye: a click on the row's icon.
    connect(m_mods, &QListWidget::itemPressed, this, [this](QListWidgetItem* item) {
        const QPoint at = m_mods->viewport()->mapFromGlobal(QCursor::pos());
        const QRect r = m_mods->visualItemRect(item);
        if (at.x() - r.left() <= m_mods->iconSize().width() + 6) {
            const int row = m_mods->row(item);
            QTimer::singleShot(0, this, [this, row] { toggleModifier(row); });
        }
    });
    connect(m_mods->model(), &QAbstractItemModel::rowsMoved, this, [this](const QModelIndex&, int start, int, const QModelIndex&, int row) {
        if (m_building) return;
        const int to = row > start ? row - 1 : row;
        QTimer::singleShot(0, this, [this, start, to] { moveModifier(start, to); });
    });
    connect(m_modRemove, &QToolButton::clicked, this, [this] { removeModifier(currentModifier()); });
    connect(m_modCollapse, &QToolButton::clicked, this, [this] {
        const bool all = QGuiApplication::keyboardModifiers() & Qt::ShiftModifier;
        collapseModifiers(all ? -1 : currentModifier());
    });
    connect(m_modBase, &QToolButton::clicked, this, [this](bool on) { setEditingBase(on); });

    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (!m_building && m_name->isModified()) setName(m_name->text());
        m_name->setModified(false);
    });
    connect(m_layer, qOverload<int>(&QComboBox::activated), this, [this](int row) {
        const int layer = m_layer->itemData(row).toInt();
        if (layer >= 0) setLayer(layer);
    });
    connect(m_color, &QToolButton::clicked, this, [this] { chooseColor(); });
    connect(m_gem, &QLineEdit::editingFinished, this, [this] {
        if (!m_building && m_gem->isModified()) setGem(m_gem->text());
        m_gem->setModified(false);
    });
    connect(m_linetype, &QToolButton::clicked, this, [this] { chooseLinetype(); });
    connect(m_mesh, qOverload<int>(&QComboBox::activated), this, [this](int row) {
        if (m_building) return;
        const int style = m_mesh->itemData(row).toInt();
        if (style < 0) return setMeshPrecision(std::nullopt);
        // Custom starts from the object's own custom values, else the file's.
        dn::DisplayPrecision p = m_doc.docExtras().mesh;
        for (const auto* o : selection())
            if (o->meshPrecision && o->meshPrecision->style == dn::MeshPrecision::Custom) {
                p = *o->meshPrecision;
                break;
            }
        p.style = dn::MeshPrecision(style);
        setMeshPrecision(p);
    });
    auto applyWidth = [this] {
        if (m_building) return;
        const int i = m_printWidth->findText(m_printWidth->currentText());
        double w = 0;
        if (i >= 0) {
            w = m_printWidth->itemData(i).toDouble();
        } else {  // typed: "0.3" or "0.3 mm"
            bool ok = false;
            w = QString(m_printWidth->currentText()).remove(QStringLiteral("mm")).trimmed().toDouble(&ok);
            if (!ok || w <= 0) return refresh();
        }
        setPrintWidth(w);
    };
    connect(m_printWidth, qOverload<int>(&QComboBox::activated), this, applyWidth);
    if (m_printWidth->lineEdit()) connect(m_printWidth->lineEdit(), &QLineEdit::editingFinished, this, applyWidth);
    connect(m_printColor, &QToolButton::clicked, this, [this] {
        const auto sel = selection();
        if (sel.empty()) return;
        QMenu menu(this);
        QAction* byLayer = menu.addAction(qtr("ByLayer"));
        QAction* pick = menu.addAction(qtr("Choose a colour…"));
        QAction* got = menu.exec(QCursor::pos());
        if (got == byLayer) {
            setPrintColor(ON_Color::UnsetColor);
        } else if (got == pick) {
            const ON_Color start = sel[0]->printColor != ON_Color::UnsetColor ? sel[0]->printColor : m_doc.displayColor(*sel[0]);
            const QColor c = QColorDialog::getColor(QColor(start.Red(), start.Green(), start.Blue()), this, qtr("Print color"));
            if (c.isValid()) setPrintColor(ON_Color(c.red(), c.green(), c.blue()));
        }
    });
    refresh();
}

void PropertiesPanel::edit(const std::function<void()>& change)
{
    // Inside a running command the change is part of its step; otherwise it is a step of its own.
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Properties");
    change();
    if (own) m_doc.endUndo();
}

std::vector<const dn::Object*> PropertiesPanel::selection() const
{
    std::vector<const dn::Object*> out;
    for (dn::ObjectId id : m_doc.selected())
        if (const dn::Object* o = m_doc.find(id)) out.push_back(o);
    return out;
}

QString PropertiesPanel::typeText() const { return m_type->text(); }
QString PropertiesPanel::geometryText() const { return m_geometry->text(); }

void PropertiesPanel::refresh()
{
    m_building = true;
    const auto sel = selection();
    const bool any = !sel.empty();
    for (QWidget* w : std::initializer_list<QWidget*>{m_name, m_layer, m_color, m_linetype, m_printWidth, m_printColor}) w->setEnabled(any);
    // The display mesh: only surfaces and polysurfaces have one of their own.
    std::vector<const dn::Object*> breps;
    for (const auto* o : sel)
        if (o->geometry && ON_Brep::Cast(o->geometry.get())) breps.push_back(o);
    m_mesh->setEnabled(!breps.empty());
    if (breps.empty()) {
        m_mesh->setCurrentIndex(-1);
    } else {
        const auto styleOf = [](const dn::Object* o) { return o->meshPrecision ? int(o->meshPrecision->style) : -1; };
        bool one = true;
        for (const auto* o : breps) one = one && styleOf(o) == styleOf(breps[0]);
        m_mesh->setCurrentIndex(one ? m_mesh->findData(styleOf(breps[0])) : -1);
    }
    if (!any) {
        m_type->setText(qtr("No objects selected"));
        if (!m_name->hasFocus()) m_name->clear();
        m_layer->clear();
        m_color->setText(QString());
        m_color->setIcon(QIcon());
        m_linetype->setText(QString());
        m_linetype->setIcon(QIcon());
        m_printWidth->setCurrentIndex(-1);
        m_printWidth->setEditText(QString());
        m_printColor->setText(QString());
        m_printColor->setIcon(QIcon());
        m_geometry->clear();
        m_form->setRowVisible(m_gem, false);
        m_building = false;
        refreshModifiers();
        refreshPattern();  // card 63A
        return;
    }
    // Type: one object's kind, or how many of each.
    if (sel.size() == 1) {
        m_type->setText(kindOf(*sel[0]->geometry));
    } else {
        std::map<std::string, int> kinds;
        for (const auto* o : sel) ++kinds[kindWord(*o->geometry)];
        QStringList parts;
        for (const auto& [k, n] : kinds) parts << kindCount(k.c_str(), n);
        m_type->setText(qtr("%1 objects (%2)", sel.size(), parts.join(qtr(", "))));
    }
    auto same = [&](auto get) {
        for (const auto* o : sel)
            if (get(*o) != get(*sel[0])) return false;
        return true;
    };
    // Name.
    if (!m_name->hasFocus()) {
        if (same([](const dn::Object& o) { return o.name; })) {
            m_name->setText(QString::fromStdString(sel[0]->name));
            m_name->setPlaceholderText(qtr("(no name)"));
        } else {
            m_name->clear();
            m_name->setPlaceholderText(varies());
        }
    }
    // Layer: every layer, sublayers indented; "(varies)" first when they differ.
    m_layer->clear();
    const auto& layers = m_doc.layers();
    const bool oneLayer = same([](const dn::Object& o) { return o.layer; });
    if (!oneLayer) m_layer->addItem(varies(), -1);
    std::function<void(int, int)> add = [&](int parent, int depth) {
        for (size_t i = 0; i < layers.size(); ++i)
            if (layers[i].parent == parent) {
                m_layer->addItem(swatch(layers[i].color), QString(depth * 3, ' ') + QString::fromStdString(layers[i].name), int(i));
                add(int(i), depth + 1);
            }
    };
    add(-1, 0);
    m_layer->setCurrentIndex(oneLayer ? m_layer->findData(sel[0]->layer) : 0);
    // Display colour.
    if (!same([](const dn::Object& o) { return o.color; })) {
        m_color->setIcon(QIcon());
        m_color->setText(varies());
    } else if (sel[0]->color == ON_Color::UnsetColor) {
        m_color->setIcon(swatch(m_doc.displayColor(*sel[0])));
        m_color->setText(qtr("ByLayer"));
    } else {
        const ON_Color c = sel[0]->color;
        m_color->setIcon(swatch(c));
        m_color->setText(QStringLiteral("%1, %2, %3").arg(c.Red()).arg(c.Green()).arg(c.Blue()));
    }
    // Linetype.
    if (!same([](const dn::Object& o) { return o.linetype; })) {
        m_linetype->setIcon(QIcon());
        m_linetype->setText(varies());
    } else {
        const int lt = sel[0]->linetype;
        const ON_Linetype* look = m_doc.effectiveLinetype(*sel[0]);
        m_linetype->setIcon(QIcon(LinetypeLook::pixmap(look, 40, 0.75)));
        m_linetype->setText(lt < 0 ? qtr("ByLayer") : LinetypeLook::name(&m_doc.linetypes()[size_t(lt)]));
    }
    // Print width and colour (docs/commands/files_print.md).
    if (!same([](const dn::Object& o) { return o.printWidth; })) {
        m_printWidth->setCurrentIndex(-1);
        m_printWidth->setEditText(varies());
    } else {
        const int i = m_printWidth->findData(sel[0]->printWidth);
        if (i >= 0) m_printWidth->setCurrentIndex(i);
        else m_printWidth->setEditText(QStringLiteral("%1 mm").arg(sel[0]->printWidth));
    }
    if (!same([](const dn::Object& o) { return unsigned(o.printColor); })) {
        m_printColor->setIcon(QIcon());
        m_printColor->setText(varies());
    } else if (sel[0]->printColor == ON_Color::UnsetColor) {
        m_printColor->setIcon(QIcon());
        m_printColor->setText(qtr("ByLayer"));
    } else {
        const ON_Color c = sel[0]->printColor;
        QPixmap px(14, 14);
        px.fill(QColor(c.Red(), c.Green(), c.Blue()));
        m_printColor->setIcon(QIcon(px));
        m_printColor->setText(QStringLiteral("%1, %2, %3").arg(c.Red()).arg(c.Green()).arg(c.Blue()));
    }
    // Geometry: one object only.
    m_geometry->setText(sel.size() == 1 ? detailOf(*sel[0]->geometry) : QString());
    // A gem (jewelry card): its cut, size and proportions.
    const auto gem = sel.size() == 1 && sel[0]->geometry ? dn::gemOf(*sel[0]->geometry) : std::nullopt;
    m_form->setRowVisible(m_gem, gem.has_value());
    if (gem && !m_gem->hasFocus()) {
        m_gem->setText(QString::fromStdString(dn::gemSpecText(gem->spec)));  // i18n: as is
        m_gem->setModified(false);
    }
    m_building = false;
    refreshModifiers();
    refreshPattern();  // card 63A
}

// ---- card 62A: where it came from, and its modifier stack ----------------------------------------------------------

const dn::Object* PropertiesPanel::stackObject() const
{
    const auto sel = m_doc.selected();
    return sel.size() == 1 ? m_doc.find(sel[0]) : nullptr;
}

int PropertiesPanel::currentModifier() const
{
    const dn::Object* o = stackObject();
    if (!o || !o->modifiers) return -1;
    for (size_t i = 0; i < o->modifiers->layers.size(); ++i)
        if (o->modifiers->layers[i].id == m_layerId) return int(i);
    return o->modifiers->layers.empty() ? -1 : int(o->modifiers->layers.size()) - 1;
}

void PropertiesPanel::chooseModifier(int layer)
{
    const dn::Object* o = stackObject();
    if (!o || !o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size())) return;
    m_layerId = o->modifiers->layers[size_t(layer)].id;
    refreshModifiers();
}

void PropertiesPanel::showModifiers()
{
    refresh();
    if (m_mods->isVisible()) m_mods->setFocus();
}

void PropertiesPanel::refreshModifiers()
{
    if (m_dragging) return;  // a value being dragged: the rows stay as they are
    const dn::Object* o = stackObject();
    // Where it came from: the command and the objects it was made from (made_by), History's parents.
    QString from;
    if (o) {
        const dn::HistoryRecord* h = dn::historyOf(*o);
        if (h) from = qtr("From objects: %1, made with history from %2 objects (changes when they change)", words(h->command), int(h->parents.size()));
        else if (o->madeBy && !o->madeBy->from.empty())
            from = qtr("From objects: %1 made it from %2 objects", words(o->madeBy->command), int(o->madeBy->from.size()));
        else if (o->madeBy && !o->madeBy->command.empty())
            from = qtr("From objects: none (%1 made it)", words(o->madeBy->command));
        else
            from = qtr("From objects: none");
        // Card 62B: a reference copy says which objects share its base and first layers.
        if (o->modifiers && !o->modifiers->shareKey.empty()) {
            const std::vector<dn::ObjectId> others = dn::sharersOf(m_doc, o->id);
            if (!others.empty()) {
                QStringList ids;
                for (dn::ObjectId x : others) ids << QString::number(qulonglong(x));
                const int n = int(std::min(o->modifiers->shared, o->modifiers->layers.size()));
                from += QLatin1Char('\n') + (n > 0 ? qtr("Reference copy: shares its base and first %1 layers with objects %2", n, ids.join(QStringLiteral(", ")))
                                                     : qtr("Reference copy: shares its base with objects %1", ids.join(QStringLiteral(", "))));
            }
        }
    }
    m_from->setText(from);
    m_from->setVisible(o != nullptr);
    refreshGenerator();
    m_modBox->setVisible(o != nullptr);
    m_building = true;
    m_mods->clear();
    const dn::ModifierStack* s = o ? o->modifiers.get() : nullptr;
    const int current = currentModifier();
    // Card 62B: the layers shared with other reference copies are marked (a change to them changes every copy).
    const size_t sharedRows = s && !s->shareKey.empty() && !dn::sharersOf(m_doc, o->id).empty() ? std::min(s->shared, s->layers.size()) : 0;
    if (s)
        for (size_t i = 0; i < s->layers.size(); ++i) {
            const dn::Modifier& m = s->layers[i];
            QString text = QStringLiteral("%1  %2").arg(words(m.id), qtr(dn::modifierKindName(m.kind)));
            if (i < sharedRows) text += QStringLiteral("  ⇄ ") + qtr("shared");
            // Card MOD-EDGES: a Fillet or Chamfer still waiting for its edges is no fault; it says what to do.
            const bool waiting = dn::layerNeedsParts(m);
            if (waiting) text += QStringLiteral("  ") + qtr("(pick edges)");
            else if (i < s->cache.size() && !s->cache[i].problem.empty()) text += QStringLiteral("  ⚠");
            auto* item = new QListWidgetItem(eyeIcon(m.enabled), text, m_mods);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
            if (waiting) item->setToolTip(pickHint(m));
            else if (i < s->cache.size() && !s->cache[i].problem.empty()) item->setToolTip(words(s->cache[i].problem));
            else if (i < sharedRows) item->setToolTip(qtr("Shared with the other reference copies: a change here changes all of them"));
            else item->setToolTip(words(dn::modifierKind(m.kind).about));
            if (!m.enabled) item->setForeground(QColor(140, 140, 140));
        }
    if (current >= 0) m_mods->setCurrentRow(current);
    m_mods->setVisible(s && !s->layers.empty());
    m_modRemove->setEnabled(current >= 0);
    m_modCollapse->setEnabled(current >= 0);
    m_modBase->setEnabled(s != nullptr);
    m_modBase->setChecked(s && s->editingBase);
    m_building = false;
    rebuildModifierValues();
}

void PropertiesPanel::rebuildModifierValues()
{
    while (QLayoutItem* it = m_params->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    const dn::Object* o = stackObject();
    const int layer = currentModifier();
    if (!o || !o->modifiers || layer < 0) {
        m_paramBox->setVisible(false);
        return;
    }
    m_paramBox->setVisible(true);
    const dn::Modifier& m = o->modifiers->layers[size_t(layer)];
    int row = 0;
    if (dn::layerNeedsParts(m)) {
        // Card MOD-EDGES: no edges yet: what to do, in the panel's language, not as a fault.
        auto* hint = new QLabel(pickHint(m), m_paramBox);
        hint->setObjectName(QStringLiteral("PickHint"));
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #2a6bb0"));
        m_params->addWidget(hint, row++, 0, 1, 3);
    } else if (layer < int(o->modifiers->cache.size()) && !o->modifiers->cache[size_t(layer)].problem.empty()) {
        auto* warn = new QLabel(words(o->modifiers->cache[size_t(layer)].problem), m_paramBox);  // i18n: as is (the core's English)
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #b05000"));
        m_params->addWidget(warn, row++, 0, 1, 3);
    }
    for (const dn::ModParamSpec& spec : dn::modifierKind(m.kind).params) {
        const dn::ModParam* p = m.param(spec.name);
        if (!p || p->type == dn::ModParamType::Points) continue;
        const QString name = QString::fromLatin1(spec.name);
        auto* label = new QLabel(qtr(spec.name), m_paramBox);
        label->setToolTip(words(spec.about));
        m_params->addWidget(label, row, 0);
        switch (p->type) {
        case dn::ModParamType::Number: {
            auto* box = new QDoubleSpinBox(m_paramBox);
            box->setObjectName(QStringLiteral("Value_") + name);
            box->setDecimals(3);
            const double lo = spec.min < spec.max ? std::min(spec.min, p->number) : -1e6, hi = spec.min < spec.max ? std::max(spec.max, p->number) : 1e6;
            box->setRange(lo, hi);
            box->setValue(p->number);
            box->setToolTip(words(spec.about));
            m_params->addWidget(box, row, spec.min < spec.max ? 2 : 1, 1, spec.min < spec.max ? 1 : 2);
            connect(box, &QDoubleSpinBox::editingFinished, this, [this, layer, name, box] {
                setModifierValue(layer, name, QString::number(box->value(), 'g', 12));
            });
            if (spec.min < spec.max) {
                auto* slider = new QSlider(Qt::Horizontal, m_paramBox);
                slider->setObjectName(QStringLiteral("Slider_") + name);
                slider->setRange(0, 1000);
                slider->setValue(int(std::lround((p->number - lo) / (hi - lo) * 1000)));
                m_params->addWidget(slider, row, 1);
                auto valueAt = [lo, hi](int v) { return lo + (hi - lo) * v / 1000.0; };
                connect(slider, &QSlider::sliderMoved, this, [this, layer, name, box, valueAt](int v) {
                    box->blockSignals(true);
                    box->setValue(valueAt(v));
                    box->blockSignals(false);
                    dragModifierValue(layer, name, valueAt(v), false);
                });
                connect(slider, &QSlider::sliderReleased, this, [this, layer, name, slider, valueAt] {
                    dragModifierValue(layer, name, valueAt(slider->value()), true);
                });
            }
            break;
        }
        case dn::ModParamType::Integer: {
            auto* box = new QSpinBox(m_paramBox);
            box->setObjectName(QStringLiteral("Value_") + name);
            box->setRange(spec.min < spec.max ? int(spec.min) : -100000, spec.min < spec.max ? int(spec.max) : 100000);
            box->setValue(int(std::lround(p->number)));
            box->setToolTip(words(spec.about));
            m_params->addWidget(box, row, 1, 1, 2);
            connect(box, &QSpinBox::editingFinished, this, [this, layer, name, box] { setModifierValue(layer, name, QString::number(box->value())); });
            break;
        }
        case dn::ModParamType::Bool: {
            auto* box = new QCheckBox(m_paramBox);
            box->setObjectName(QStringLiteral("Value_") + name);
            box->setChecked(p->flag);
            box->setToolTip(words(spec.about));
            m_params->addWidget(box, row, 1, 1, 2);
            connect(box, &QCheckBox::toggled, this, [this, layer, name](bool on) { setModifierValue(layer, name, on ? QStringLiteral("Yes") : QStringLiteral("No")); });
            break;
        }
        case dn::ModParamType::Point:
        case dn::ModParamType::Vector:
        case dn::ModParamType::Text: {
            auto* line = new QLineEdit(words(dn::paramText(*p)), m_paramBox);
            line->setObjectName(QStringLiteral("Value_") + name);
            line->setToolTip(words(spec.about));
            if (const int parts = dn::modParamParts(m.kind, spec.name)) {
                // Card MOD-EDGES: picked in the view (Pick...); the names stay editable for those who type them. The
                // field says how many, the tooltip lists them one a line.
                QStringList names;
                for (const QString& n : line->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) names << n.trimmed();
                const QString count = names.isEmpty() ? (parts == 1 ? qtr("no edges") : qtr("no faces"))
                                                      : parts == 1 ? qtr("%1 edges", int(names.size()))
                                                                   : qtr("%1 faces", int(names.size()));
                line->setPlaceholderText(parts == 1 ? qtr("none yet: Pick… and click them") : qtr("none: a closed shell"));
                line->setToolTip(names.isEmpty() ? words(spec.about) : count + QLatin1Char('\n') + names.join(QLatin1Char('\n')));
                auto* pick = new QToolButton(m_paramBox);
                pick->setObjectName(QStringLiteral("Pick_") + name);
                pick->setText(qtr("Pick…"));
                pick->setToolTip(parts == 1 ? qtr("Pick the edges in the view: click to add or drop one, Enter when done, Esc to give up (%1)", count)
                                            : qtr("Pick the faces in the view: click to add or drop one, Enter when done, Esc to give up (%1)", count));
                if (names.isEmpty() && parts == 1) pick->setStyleSheet(QStringLiteral("font-weight: bold"));
                pick->setEnabled(bool(m_partsPicker) && !o->modifiers->editingBase);
                auto* both = new QWidget(m_paramBox);
                auto* h = new QHBoxLayout(both);
                h->setContentsMargins(0, 0, 0, 0);
                h->setSpacing(4);
                h->addWidget(line, 1);
                h->addWidget(pick);
                m_params->addWidget(both, row, 1, 1, 2);
                connect(pick, &QToolButton::clicked, this, [this, layer, name] { pickModifierParts(layer, name); });
                connect(line, &QLineEdit::editingFinished, this, [this, layer, name, line] {
                    if (line->isModified()) setModifierValue(layer, name, line->text());
                });
                break;
            }
            m_params->addWidget(line, row, 1, 1, 2);
            connect(line, &QLineEdit::editingFinished, this, [this, layer, name, line] {
                if (line->isModified()) setModifierValue(layer, name, line->text());
            });
            break;
        }
        default: {
            auto* shown = new QLabel(words(dn::paramText(*p)), m_paramBox);  // i18n: as is (numbers and kinds)
            shown->setToolTip(words(spec.about));
            m_params->addWidget(shown, row, 1, 1, 2);
            break;
        }
        }
        ++row;
    }
}

bool PropertiesPanel::changeStack(const QString& step, const std::function<bool(dn::ObjectId)>& f)
{
    const dn::Object* o = stackObject();
    if (!o) return false;
    const dn::ObjectId id = o->id;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo(step.toStdString());
    const bool ok = f(id);
    if (own) {
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
    }
    refresh();
    return ok;
}

bool PropertiesPanel::addModifier(int kind)
{
    std::string why;
    const bool ok = changeStack(QStringLiteral("AddModifier"), [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        auto s = dn::stackOf(m_doc, *o);
        const auto input = dn::evaluateStack(*s, m_doc.absoluteTolerance(), true).geometry;  // placed (62B)
        dn::Modifier m = dn::defaultModifier(dn::ModKind(kind), input ? *input : *o->geometry, ON_Plane::World_xy);
        m.id = "m" + std::to_string(s->nextId++);
        m_layerId = m.id;
        // Card MOD-EDGES: edges picked on the object (Ctrl+Shift click) are a new Fillet's or Chamfer's edges.
        if (dn::layerNeedsParts(m))
            if (const std::string picked = dn::pickedEdgeNames(m_doc, *s, id); !picked.empty()) m.param("Edges")->text = picked;
        s->layers.push_back(m);
        s->cache.resize(s->layers.size());
        return dn::applyStack(m_doc, id, s, &why);
    });
    if (!ok && !why.empty()) m_say(words(why));  // i18n: as is
    return ok;
}

bool PropertiesPanel::toggleModifier(int layer)
{
    return changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        if (!o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size())) return false;
        auto s = dn::editedCopy(*o->modifiers, size_t(layer));
        s->layers[size_t(layer)].enabled = !s->layers[size_t(layer)].enabled;
        return dn::applyStack(m_doc, id, s);
    });
}

bool PropertiesPanel::moveModifier(int from, int to)
{
    std::string why;
    const bool ok = changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        if (!o->modifiers) return false;
        const int n = int(o->modifiers->layers.size());
        if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
        auto s = dn::editedCopy(*o->modifiers, size_t(std::min(from, to)));
        dn::Modifier m = s->layers[size_t(from)];
        s->layers.erase(s->layers.begin() + from);
        s->layers.insert(s->layers.begin() + to, m);
        return dn::applyStack(m_doc, id, s, &why);
    });
    if (!ok && !why.empty()) m_say(words(why));  // card 62B: a layer refused among the shared ones (i18n: as is)
    return ok;
}

bool PropertiesPanel::removeModifier(int layer)
{
    return changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        if (!o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size())) return false;
        auto s = dn::editedCopy(*o->modifiers, size_t(layer));
        s->layers.erase(s->layers.begin() + layer);
        s->cache.erase(s->cache.begin() + layer);
        return dn::applyStack(m_doc, id, s);
    });
}

bool PropertiesPanel::collapseModifiers(int upTo)
{
    return changeStack(QStringLiteral("CollapseModifiers"), [&](dn::ObjectId id) { return dn::collapseStack(m_doc, id, upTo); });
}

bool PropertiesPanel::setEditingBase(bool on)
{
    return changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) { return dn::setEditingBase(m_doc, id, on); });
}

bool PropertiesPanel::setModifierValue(int layer, const QString& name, const QString& value)
{
    std::string why;
    const bool ok = changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        if (!o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size())) return false;
        auto s = dn::editedCopy(*o->modifiers, size_t(layer));
        if (!dn::setParam(s->layers[size_t(layer)], name.toStdString(), value.toStdString(), &m_doc, why)) return false;
        if (s->layers[size_t(layer)] == o->modifiers->layers[size_t(layer)]) return false;  // unchanged
        return dn::applyStack(m_doc, id, s);
    });
    if (!ok && !why.empty()) m_say(words(why));  // i18n: as is
    return ok;
}

bool PropertiesPanel::pickModifierParts(int layer, const QString& name)
{
    const dn::Object* o = stackObject();
    if (!o || !o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size()) || !m_partsPicker) return false;
    const dn::Modifier& m = o->modifiers->layers[size_t(layer)];
    if (!dn::modParamParts(m.kind, name.toStdString())) return false;
    m_layerId = m.id;
    return m_partsPicker(o->id, QString::fromStdString(m.id), name);
}

bool PropertiesPanel::dragModifierValue(int layer, const QString& name, double value, bool release)
{
    const dn::Object* o = stackObject();
    if (!o || !o->modifiers || layer < 0 || layer >= int(o->modifiers->layers.size())) return false;
    if (!m_dragging || m_dragId != o->id || m_dragLayer != layer) {
        // The drag starts: the stack and the shape as they are, and a working copy whose earlier layers stay cached.
        m_dragging = true;
        m_dragId = o->id;
        m_dragLayer = layer;
        m_dragStart = o->modifiers;
        m_dragGeometry = o->geometry;
        m_dragWork = dn::editedCopy(*o->modifiers, size_t(layer));
        dn::evaluateStack(*m_dragWork, m_doc.absoluteTolerance(), false);
    }
    auto s = dn::editedCopy(*m_dragWork, size_t(layer));
    std::string why;
    if (!dn::setParam(s->layers[size_t(layer)], name.toStdString(), QString::number(value, 'g', 12).toStdString(), &m_doc, why)) return false;
    if (!release) return dn::showLive(m_doc, m_dragId, *s);
    // Let go: the shape put back as it was (so undo returns to it), then the change as one step, worked out fine.
    m_doc.swapGeometry(m_dragId, m_dragGeometry);
    m_dragging = false;
    m_dragWork.reset();
    m_dragStart.reset();
    m_dragGeometry.reset();
    return changeStack(QStringLiteral("EditModifiers"), [&](dn::ObjectId id) { return dn::applyStack(m_doc, id, s); });
}

bool PropertiesPanel::setGem(const QString& words)
{
    const auto sel = m_doc.selected();
    const dn::Object* o = sel.size() == 1 ? m_doc.find(sel[0]) : nullptr;
    const auto gem = o && o->geometry ? dn::gemOf(*o->geometry) : std::nullopt;
    if (!gem) return false;
    std::string why;
    const auto spec = dn::parseGemSpec(words.toStdString(), gem->spec, &why);
    bool ok = spec.has_value();
    if (ok && *spec != gem->spec) edit([&] { ok = dn::changeGem(m_doc, sel[0], *spec, &why); });
    if (!ok) m_say(QString::fromStdString(why));  // i18n: as is
    refresh();
    return ok;
}

void PropertiesPanel::setName(const QString& name)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectName(id, name.trimmed().toStdString());
    });
}

void PropertiesPanel::setLayer(int layer)
{
    const auto sel = m_doc.selected();
    if (layer < 0 || layer >= int(m_doc.layers().size())) return;
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectLayer(id, layer);
    });
    // An object moved to a layer that is off or locked drops out of the selection: say where it went.
    if (!m_doc.layerShown(layer) || m_doc.layerLocked(layer))
        m_say(qtr("Moved to %1, which is off or locked.", QString::fromStdString(m_doc.layers()[size_t(layer)].name)));
}

void PropertiesPanel::setColor(const ON_Color& color)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectColor(id, color);
    });
}

void PropertiesPanel::setPrintWidth(double mm)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectPrintWidth(id, mm);
    });
}

void PropertiesPanel::setMeshPrecision(const std::optional<dn::DisplayPrecision>& p)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel)
            if (const dn::Object* o = m_doc.find(id); o && o->geometry && ON_Brep::Cast(o->geometry.get())) m_doc.setObjectMeshPrecision(id, p);
    });
}

void PropertiesPanel::setPrintColor(const ON_Color& color)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectPrintColor(id, color);
    });
}

void PropertiesPanel::setLinetype(int linetype)
{
    const auto sel = m_doc.selected();
    edit([&] {
        for (dn::ObjectId id : sel) m_doc.setObjectLinetype(id, linetype);
    });
}

void PropertiesPanel::chooseColor()
{
    const auto sel = selection();
    if (sel.empty()) return;
    QMenu menu(this);
    QAction* byLayer = menu.addAction(qtr("ByLayer"));
    QAction* pick = menu.addAction(qtr("Choose a colour…"));
    QAction* got = menu.exec(QCursor::pos());
    if (got == byLayer) {
        setColor(ON_Color::UnsetColor);
    } else if (got == pick) {
        const ON_Color start = m_doc.displayColor(*sel[0]);
        const QColor c = QColorDialog::getColor(QColor(start.Red(), start.Green(), start.Blue()), this, qtr("Display colour"));
        if (c.isValid()) setColor(ON_Color(c.red(), c.green(), c.blue()));
    }
}

void PropertiesPanel::chooseLinetype()
{
    const auto sel = selection();
    if (sel.empty()) return;
    std::vector<LinetypeLook::Choice> choices{{qtr("ByLayer"), -1, m_doc.effectiveLinetype([&] {
                                                   dn::Object o = *sel[0];
                                                   o.linetype = -1;
                                                   return o;
                                               }())}};
    const auto& table = m_doc.linetypes();
    for (int k = 0; k < int(table.size()); ++k) choices.push_back({LinetypeLook::name(&table[size_t(k)]), k, &table[size_t(k)]});
    std::optional<int> current;
    bool same = true;
    for (const auto* o : sel) same = same && o->linetype == sel[0]->linetype;
    if (same) current = sel[0]->linetype;
    if (const auto v = LinetypeLook::choose(this, choices, current)) setLinetype(*v);
}

// ---- card 63A: a pattern piece ------------------------------------------------------------------------------------------

const dn::Object* PropertiesPanel::patternObject() const
{
    const auto sel = m_doc.selected();
    if (sel.size() != 1) return nullptr;
    const dn::Object* o = m_doc.find(sel[0]);
    if (!o) return nullptr;
    if (o->pattern) return o;
    return dn::pieceOfProxy(m_doc, *o);
}

QString PropertiesPanel::patternText() const { return m_pieceParts ? m_pieceParts->text() : QString(); }

void PropertiesPanel::refreshPattern()
{
    const dn::Object* o = patternObject();
    m_patternBox->setVisible(o != nullptr);
    if (!o) return;
    const bool was = m_building;
    m_building = true;
    const dn::PatternPiece& p = *o->pattern;
    if (!m_pieceName->hasFocus()) {
        m_pieceName->setText(words(p.name));
        m_pieceName->setModified(false);
    }
    m_pieceKind->setCurrentIndex(p.rigid ? 1 : 0);
    m_pieceShrink->setValue(p.shrink);
    m_pieceForce->setValue(p.force);
    m_pieceThickness->setValue(p.thickness);
    QPixmap swatch(14, 14);
    swatch.fill(QColor(p.color.Red(), p.color.Green(), p.color.Blue()));
    m_pieceColor->setIcon(QIcon(swatch));
    m_pieceColor->setText(QColor(p.color.Red(), p.color.Green(), p.color.Blue()).name());
    if (!m_pieceGrain->hasFocus()) {
        m_pieceGrain->setText(p.grain ? QString::number(*p.grain, 'g', 6) : QString());
        m_pieceGrain->setModified(false);
    }
    // Its segments (with their lengths) and the seams on them.
    QStringList lines;
    QStringList segs;
    for (const dn::PatternSegment& s : p.segments) segs << QStringLiteral("%1 %2").arg(words(s.name)).arg(dn::segmentLength(*o, s), 0, 'g', 5);
    lines << qtr("Segments: %1", segs.join(QStringLiteral(", ")));
    for (const dn::SeamAt& at : dn::allSeams(m_doc)) {
        bool mine = at.seam->a.piece == o->uuid;
        for (const dn::SeamSide& b : at.seam->b) mine = mine || b.piece == o->uuid;
        if (!mine) continue;
        const dn::SeamCheck c = dn::checkSeam(m_doc, *at.seam);
        QStringList b;
        for (const dn::SeamSide& x : at.seam->b) b << words(dn::segmentRefName(m_doc, x));
        QString line = QStringLiteral("%1: %2 ↔ %3").arg(words(at.seam->name), words(dn::segmentRefName(m_doc, at.seam->a)), b.join(QStringLiteral(" + ")));
        if (at.seam->reversed) line += QStringLiteral(" (") + qtr("reversed") + QLatin1Char(')');
        if (c.mismatch) line += QStringLiteral("  ⚠ ") + qtr("lengths differ by %1", QString::number(c.difference, 'g', 4));
        if (c.broken) line += QStringLiteral("  ⚠ ") + qtr("a side is gone");
        lines << line;
    }
    if (!p.gone.empty()) {
        QStringList g;
        for (const std::string& s : p.gone) g << words(s);
        lines << qtr("Lost to edits: %1", g.join(QStringLiteral(", ")));
    }
    m_pieceParts->setText(lines.join(QLatin1Char('\n')));
    m_building = was;
}

bool PropertiesPanel::changePiece(const std::function<void(dn::PatternPiece&)>& f)
{
    const dn::Object* o = patternObject();
    if (!o) return false;
    const dn::ObjectId id = o->id;
    bool ok = false;
    std::string why;
    edit([&] { ok = dn::setPieceProperties(m_doc, id, f, &why); });
    if (!ok && !why.empty()) m_say(words(why));
    refresh();
    return ok;
}

bool PropertiesPanel::setPieceName(const QString& name)
{
    const dn::Object* o = patternObject();
    if (!o) return false;
    const dn::ObjectId id = o->id;
    bool ok = false;
    std::string why;
    edit([&] { ok = dn::renamePiece(m_doc, id, name.trimmed().toStdString(), &why); });
    if (!ok) m_say(words(why));
    refresh();
    return ok;
}

bool PropertiesPanel::setPieceKind(bool rigid)
{
    return changePiece([rigid](dn::PatternPiece& p) { p.rigid = rigid; });
}
bool PropertiesPanel::setPieceShrink(double v)
{
    return changePiece([v](dn::PatternPiece& p) { p.shrink = v; });
}
bool PropertiesPanel::setPieceForce(double v)
{
    return changePiece([v](dn::PatternPiece& p) { p.force = v; });
}
bool PropertiesPanel::setPieceThickness(double v)
{
    return changePiece([v](dn::PatternPiece& p) { p.thickness = v; });
}
bool PropertiesPanel::setPieceColor(const ON_Color& c)
{
    return changePiece([c](dn::PatternPiece& p) { p.color = c; });
}
bool PropertiesPanel::setPieceGrain(std::optional<double> degrees)
{
    return changePiece([degrees](dn::PatternPiece& p) { p.grain = degrees; });
}

// ---- card CODEGEN: a code generator's object -----------------------------------------------------------------------------

void PropertiesPanel::refreshGenerator()
{
    const dn::Object* o = stackObject();
    const dn::gen::Store store = o ? dn::gen::readStore(m_doc) : dn::gen::Store{};
    const auto og = o ? dn::gen::objectGenerator(store, m_doc, *o) : std::nullopt;
    if (!og || !og->generator) {
        if (!m_genSliders->dragging()) m_genSliders->showObject(0);
        m_genBox->setVisible(false);
        return;
    }
    const dn::gen::Generator& g = *og->generator;
    m_genTitle->setText(qtr("Generator %1 (run %2): change a value to run it again; the objects keep their ids and the steps done on them after run again.",
                            QString::fromStdString(g.name), QString::fromStdString(og->run->id)));
    m_genSliders->showObject(o->id);
    m_genBox->setVisible(true);
}

void PropertiesPanel::setGeneratorRunner(LineRunner f) { m_genSliders->setRunner(std::move(f)); }

void PropertiesPanel::setGeneratorHooks(const GeneratorSliders::Hooks& h) { m_genSliders->setHooks(h); }

bool PropertiesPanel::setGeneratorValue(const QString& name, const QString& value)
{
    const dn::Object* o = stackObject();
    if (!o) return false;
    m_genSliders->showObject(o->id);
    const bool ok = m_genSliders->commitValue(name, value);
    refresh();
    return ok;
}

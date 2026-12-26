// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2: see MaterialsPanel.h.
#include "MaterialsPanel.h"
#include "PlaceholderIcon.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QImageReader>
#include <QLineEdit>
#include <QPolygonF>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QScrollArea>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>
#include <QHash>
#include <QDateTime>

#include <algorithm>
#include <cmath>
#include <string>

#include "Language.h"
#include "core/Document.h"
#include "core/MaterialLibrary.h"

namespace ml = dn::matlib;

namespace {

constexpr int kBall = 44;      // the swatch's ball, points
constexpr int kColumns = 3;
constexpr double kPi = 3.14159265358979323846;

QColor qcolour(const ON_Color& c) { return QColor(c.Red(), c.Green(), c.Blue()); }
ON_Color oncolour(const QColor& c) { return ON_Color(c.red(), c.green(), c.blue()); }

QColor mixed(const QColor& a, const QColor& b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t), float(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}

}  // namespace

QPixmap MaterialsPanel::ball(const QColor& colour, double metallic, double roughness, double transmission, bool emissive, int size,
                             qreal dpr)
{
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(2, 2, size - 4, size - 4);
    QPainterPath circle;
    circle.addEllipse(r);
    // Glass: a checker behind it shows through.
    if (transmission > 0) {
        p.save();
        p.setClipPath(circle);
        const int cell = std::max(4, size / 6);
        for (int y = 0; y < size; y += cell)
            for (int x = 0; x < size; x += cell)
                p.fillRect(QRect(x, y, cell, cell), ((x / cell + y / cell) % 2) ? QColor(150, 150, 150) : QColor(225, 225, 225));
        p.restore();
    }
    // The body: lit from the upper left; a metal mirrors a dark horizon band, a rough surface spreads its light.
    const QPointF light(r.left() + r.width() * 0.34, r.top() + r.height() * 0.3);
    QRadialGradient body(light, r.width() * 0.78);
    const QColor base = colour;
    const double alpha = transmission > 0 ? 0.35 : 1.0;
    auto a = [&](QColor c) { c.setAlphaF(float(alpha)); return c; };
    if (emissive) {
        body.setColorAt(0, a(QColor(255, 255, 250)));
        body.setColorAt(0.6, a(base));
        body.setColorAt(1, a(mixed(base, QColor(255, 200, 120), 0.4)));
    } else if (metallic > 0.5) {
        body.setColorAt(0, a(mixed(base, Qt::white, 0.75 - roughness * 0.4)));
        body.setColorAt(0.35, a(base));
        body.setColorAt(0.62, a(mixed(base, QColor(20, 22, 26), 0.75 - roughness * 0.3)));
        body.setColorAt(0.8, a(mixed(base, Qt::white, 0.25)));
        body.setColorAt(1, a(mixed(base, QColor(30, 30, 34), 0.4)));
    } else {
        body.setColorAt(0, a(mixed(base, Qt::white, 0.35 * (1 - roughness) + 0.1)));
        body.setColorAt(0.55, a(base));
        body.setColorAt(1, a(mixed(base, QColor(15, 15, 18), 0.55)));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(body);
    p.drawEllipse(r);
    // The highlight: small and sharp when smooth, wide and faint when rough.
    if (!emissive) {
        const double spread = 0.08 + roughness * 0.3;
        QRadialGradient hi(light, r.width() * spread);
        const double strength = (metallic > 0.5 ? 0.95 : 0.8) * (1 - roughness * 0.75);
        hi.setColorAt(0, QColor::fromRgbF(1, 1, 1, float(strength)));
        hi.setColorAt(1, QColor::fromRgbF(1, 1, 1, 0));
        p.setBrush(hi);
        p.drawEllipse(r);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 60), 1));
    p.drawEllipse(r);
    return pm;
}

QPixmap MaterialsPanel::texturedBall(const QImage& image, const QColor& tint, double metallic, double roughness, int size, double tilesAcross,
                                     qreal dpr)
{
    if (image.isNull()) return ball(tint, metallic, roughness, 0, false, size, dpr);
    const int n = int(std::lround(size * dpr));
    const QImage src = image.convertToFormat(QImage::Format_RGB32);
    QImage out(n, n, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    const double c = n / 2.0, rad = n / 2.0 - 2 * dpr;
    // The light from the upper left, toward the viewer.
    const double lx = -0.45, ly = -0.55, lz = 0.7, ll = std::sqrt(lx * lx + ly * ly + lz * lz);
    const double shine = (metallic > 0.5 ? 0.9 : 0.6) * (1 - roughness * 0.8);
    const double power = 8 + (1 - roughness) * 60;
    for (int y = 0; y < n; ++y) {
        auto* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < n; ++x) {
            const double nx = (x + 0.5 - c) / rad, ny = (y + 0.5 - c) / rad, r2 = nx * nx + ny * ny;
            if (r2 > 1) continue;
            const double nz = std::sqrt(1 - r2);
            // The image wrapped round the ball: across by the angle about the vertical, up by the height.
            const double u = (std::atan2(nx, nz) / kPi * 0.5 + 0.5) * tilesAcross * 2;
            const double v = (std::asin(std::clamp(ny, -1.0, 1.0)) / kPi + 0.5) * tilesAcross;
            const int sx = int(std::floor((u - std::floor(u)) * src.width())) % src.width();
            const int sy = int(std::floor((v - std::floor(v)) * src.height())) % src.height();
            const QRgb t = src.pixel(sx, sy);
            const double lambert = std::max(0.0, (nx * lx + ny * ly + nz * lz) / ll);
            const double light = 0.28 + 0.85 * lambert;
            // The highlight: the light's mirror direction against the view (0, 0, 1).
            const double hx = lx / ll, hy = ly / ll, hz = lz / ll + 1, hl = std::sqrt(hx * hx + hy * hy + hz * hz);
            const double spec = shine * std::pow(std::max(0.0, (nx * hx + ny * hy + nz * hz) / hl), power);
            auto ch = [&](int img, int tintc) { return std::clamp(int(img * (tintc / 255.0) * light + 255 * spec), 0, 255); };
            // A soft edge.
            const double edge = std::clamp((1 - std::sqrt(r2)) * rad / 1.2, 0.0, 1.0);
            const int a = int(255 * edge);
            line[x] = qRgba(ch(qRed(t), tint.red()) * a / 255, ch(qGreen(t), tint.green()) * a / 255, ch(qBlue(t), tint.blue()) * a / 255, a);
        }
    }
    QPixmap pm = QPixmap::fromImage(out);
    pm.setDevicePixelRatio(dpr);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 60), 1));
    p.drawEllipse(QRectF(2, 2, size - 4, size - 4));
    return pm;
}

namespace {

// An image read small (for the balls), cached by path; null when the file is not there.
QImage swatchImage(const QString& path)
{
    static QHash<QString, QImage> cache;
    if (path.isEmpty()) return {};
    const QString key = path + QLatin1Char('@') + QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch());
    if (auto it = cache.find(key); it != cache.end()) return *it;
    QImageReader r(path);
    r.setAutoTransform(true);
    if (r.size().isValid() && (r.size().width() > 256 || r.size().height() > 256)) r.setScaledSize(r.size().scaled(256, 256, Qt::KeepAspectRatio));
    const QImage img = r.read();
    if (cache.size() > 64) cache.clear();
    cache.insert(key, img);
    return img;
}

}  // namespace

MaterialsPanel::MaterialsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_h(std::move(hooks))
{
    setObjectName(QStringLiteral("MaterialsPanel"));
    build();
    fillSaved();
    refresh();
}

void MaterialsPanel::reloadSaved()
{
    m_savedKey.clear();
    fillSaved();
}

void MaterialsPanel::addSwatch(QGridLayout* grid, int index, const QString& id, const QString& name, const QPixmap& pm)
{
    addSwatch(grid, index, id, name, QIcon(pm));
}

void MaterialsPanel::addSwatch(QGridLayout* grid, int index, const QString& id, const QString& name, const QIcon& icon)
{
    auto* b = new QToolButton(this);
    b->setObjectName(QStringLiteral("swatch:") + id);
    b->setIcon(icon);
    b->setIconSize(QSize(kBall, kBall));
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setAutoRaise(true);
    // A long name on two lines ("Brushed" / "steel"), not cut short.
    QString shown = name;
    if (shown.size() > 9 && shown.contains(QLatin1Char(' '))) shown[shown.indexOf(QLatin1Char(' '))] = QLatin1Char('\n');
    b->setText(shown);
    b->setToolTip(name);
    b->setFixedWidth(80);
    QFont f = b->font();
    f.setPointSizeF(std::max(9.0, f.pointSizeF() - 2));
    b->setFont(f);
    connect(b, &QToolButton::clicked, this, [this, id] { applyPreset(id); });
    grid->addWidget(b, index / kColumns, index % kColumns, Qt::AlignLeft | Qt::AlignTop);
    m_swatches.push_back({id, b});
}

void MaterialsPanel::build()
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);
    outer->setSpacing(6);
    auto* title = new QLabel(qtrAs("render materials", "Materials"), this);
    QFont tf = title->font();
    tf.setBold(true);
    title->setFont(tf);
    outer->addWidget(title);
    m_hint = new QLabel(qtr("Select objects, then click a material."), this);
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color: #888;"));
    outer->addWidget(m_hint);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("materialsSearch"));
    m_search->setPlaceholderText(qtr("Search materials"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) { filter(t); });
    outer->addWidget(m_search);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    m_lib = new QVBoxLayout(inner);
    m_lib->setContentsMargins(0, 0, 0, 0);
    m_lib->setSpacing(2);
    // Card THREE-MAT3: the groups fold (a click on the heading); the first two are open.
    int gi = 0;
    for (const std::string& g : ml::groups()) {
        Group grp;
        grp.name = QString::fromStdString(g);
        grp.head = new QToolButton(inner);
        grp.head->setObjectName(QStringLiteral("group:") + grp.name);
        grp.head->setCheckable(true);
        grp.head->setChecked(gi++ < 2);
        grp.head->setAutoRaise(true);
        grp.head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        grp.head->setStyleSheet(QStringLiteral("QToolButton { color: #777; font-weight: bold; margin-top: 4px; border: none; }"));
        grp.body = new QWidget(inner);
        grp.grid = new QGridLayout(grp.body);
        grp.grid->setContentsMargins(0, 0, 0, 0);
        grp.grid->setSpacing(2);
        grp.grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        int i = 0;
        for (const ml::Preset& p : ml::presets())
            if (g == p.group) {
                // Roadmap 15, item 5: the ball is drawn when its button is first shown (drawing all of them took 25 ms
                // of every start, for a panel not open then, and most groups are folded).
                const ml::Preset* preset = &p;
                addSwatch(grp.grid, i++, QString::fromUtf8(p.id), qtr(p.name), PlaceholderIcon::drawnLater([preset](QPainter& g, int side) {
                              g.drawPixmap(QRect(0, 0, side, side), presetBall(*preset, kBall, side / double(kBall)));
                          }));
                grp.ids << QString::fromUtf8(p.id);
            }
        grp.head->setText(QStringLiteral("%1 (%2)").arg(qtr(g.c_str())).arg(i));
        m_lib->addWidget(grp.head);
        m_lib->addWidget(grp.body);
        const int index = int(m_groups.size());
        connect(grp.head, &QToolButton::toggled, this, [this, index](bool) { showGroups(); });
        m_groups.push_back(grp);
    }
    m_savedBox = new QWidget(inner);
    auto* sv = new QVBoxLayout(m_savedBox);
    sv->setContentsMargins(0, 0, 0, 0);
    auto* sh = new QLabel(qtr("Saved Materials"), m_savedBox);
    sh->setStyleSheet(QStringLiteral("color: #777; font-weight: bold; margin-top: 4px;"));
    sv->addWidget(sh);
    m_savedGrid = new QGridLayout;
    m_savedGrid->setSpacing(2);
    m_savedGrid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    sv->addLayout(m_savedGrid);
    m_lib->addWidget(m_savedBox);
    m_lib->addStretch(1);
    showGroups();
    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);

    // Apply to a layer, remove.
    auto* row = new QHBoxLayout;
    m_layer = new QComboBox(this);
    m_layer->setObjectName(QStringLiteral("materialsLayer"));
    m_layer->setToolTip(qtr("The layer Apply to Layer gives the material to (the selection's layer when objects are selected)"));
    m_toLayer = new QPushButton(qtr("Apply to Layer"), this);
    m_toLayer->setToolTip(qtr("Gives the material last clicked to every object on this layer"));
    connect(m_toLayer, &QPushButton::clicked, this, [this] {
        if (m_picked.isEmpty()) {
            if (m_h.say) m_h.say(qtr("Click a material first, then Apply to Layer."));
            return;
        }
        applyToLayer(m_picked, m_layer->currentData().toInt());
    });
    row->addWidget(m_layer, 1);
    row->addWidget(m_toLayer);
    outer->addLayout(row);
    auto* row2 = new QHBoxLayout;
    m_remove = new QPushButton(qtr("Remove Material"), this);
    m_remove->setToolTip(qtr("Takes the material away from the selected objects: the render window chooses again"));
    connect(m_remove, &QPushButton::clicked, this, [this] { removeMaterial(); });
    m_save = new QPushButton(qtr("Save as Asset..."), this);
    m_save->setToolTip(qtr("Saves the selected object's material in the Asset Library (under Saved Materials here)"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        if (!m_h.saveSelection) return;
        const QString name = m_h.askName ? m_h.askName(qtr("Save Material"), qtr("Name:")) : QString();
        if (!name.trimmed().isEmpty()) m_h.saveSelection(name.trimmed());
    });
    row2->addWidget(m_remove);
    row2->addWidget(m_save);
    outer->addLayout(row2);

    // The selection's material.
    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    outer->addWidget(line);
    m_current = new QLabel(this);
    m_current->setObjectName(QStringLiteral("materialsCurrent"));
    m_current->setWordWrap(true);
    outer->addWidget(m_current);
    m_controls = new QWidget(this);
    auto* grid = new QGridLayout(m_controls);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(new QLabel(qtr("Colour"), m_controls), 0, 0);
    m_colour = new QToolButton(m_controls);
    m_colour->setObjectName(QStringLiteral("materialsColour"));
    m_colour->setFixedSize(40, 18);
    connect(m_colour, &QToolButton::clicked, this, [this] { pickColour(); });
    grid->addWidget(m_colour, 0, 1, Qt::AlignLeft);
    int r = 1;
    for (const char* key : {"Roughness", "Metallic", "Opacity"}) {
        grid->addWidget(new QLabel(std::string(key) == "Opacity" ? qtrAs("material", "Opacity") : qtr(key), m_controls), r, 0);
        auto* s = new QSlider(Qt::Horizontal, m_controls);
        s->setObjectName(QStringLiteral("materials") + QString::fromUtf8(key));
        s->setRange(0, 100);
        auto* v = new QLabel(m_controls);
        v->setMinimumWidth(30);
        const QString k = QString::fromUtf8(key);
        connect(s, &QSlider::valueChanged, this, [this, k, v](int value) {
            v->setText(QString::number(value / 100.0, 'f', 2));
            if (!m_filling) sliderMoved(k, value);
        });
        grid->addWidget(s, r, 1);
        grid->addWidget(v, r, 2);
        m_sliders.push_back({k, s});
        m_values.push_back({k, v});
        ++r;
    }
    outer->addWidget(m_controls);
    buildTextures(outer);
}

void MaterialsPanel::buildTextures(QVBoxLayout* outer)
{
    m_texBox = new QWidget(this);
    m_texBox->setObjectName(QStringLiteral("materialsTextures"));
    auto* g = new QGridLayout(m_texBox);
    g->setContentsMargins(0, 4, 0, 0);
    g->setHorizontalSpacing(4);
    m_preview = new QLabel(m_texBox);
    m_preview->setObjectName(QStringLiteral("materialsPreview"));
    m_preview->setFixedSize(kBall, kBall);
    int row = 0;
    auto imageRow = [&](QGridLayout* grid, int r, const QString& kind, const QString& label, const QString& button, const QString& tip) {
        grid->addWidget(new QLabel(label, grid->parentWidget()), r, 0);
        auto* b = new QPushButton(button, grid->parentWidget());
        b->setObjectName(QStringLiteral("materialsTexture") + kind);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, [this, kind] { chooseTexture(kind); });
        auto* name = new QLabel(grid->parentWidget());
        name->setObjectName(QStringLiteral("materialsTextureName") + kind);
        name->setStyleSheet(QStringLiteral("color: #888;"));
        name->setMinimumWidth(40);
        grid->addWidget(b, r, 1);
        grid->addWidget(name, r, 2);
        m_texButtons.push_back({kind, b});
        m_texLabels.push_back({kind, name});
    };
    imageRow(g, row++, QStringLiteral("Map"), qtr("Texture"), qtr("Texture..."),
             qtr("Puts one of your own images (.png, .jpg, .webp) on the selected objects, at the tile size in metres"));
    g->addWidget(m_preview, 0, 3, 3, 1, Qt::AlignRight | Qt::AlignTop);
    auto spin = [&](const char* name, double lo, double hi, int decimals, const QString& suffix) {
        auto* sp = new QDoubleSpinBox(m_texBox);
        sp->setObjectName(QString::fromLatin1(name));
        sp->setRange(lo, hi);
        sp->setDecimals(decimals);
        sp->setSuffix(suffix);
        sp->setKeyboardTracking(false);
        sp->setButtonSymbols(QAbstractSpinBox::NoButtons);
        return sp;
    };
    g->addWidget(new QLabel(qtr("Tile size"), m_texBox), row, 0);
    auto* sizes = new QHBoxLayout;
    m_tileW = spin("materialsTileWidth", 0.001, 1000, 3, QStringLiteral(" m"));
    m_tileH = spin("materialsTileHeight", 0.001, 1000, 3, QStringLiteral(" m"));
    m_tileW->setToolTip(qtr("How wide one image is on the surface, in metres"));
    m_tileH->setToolTip(qtr("How tall one image is on the surface, in metres"));
    sizes->addWidget(m_tileW);
    sizes->addWidget(new QLabel(QStringLiteral("\u00d7"), m_texBox));  // i18n: as is
    sizes->addWidget(m_tileH);
    g->addLayout(sizes, row++, 1, 1, 2);
    g->addWidget(new QLabel(qtr("Rotation"), m_texBox), row, 0);
    m_tileRot = spin("materialsTileRotation", -360, 360, 1, QStringLiteral("\u00b0"));
    m_tileRot->setToolTip(qtr("The image turned on the surface, degrees"));
    g->addWidget(m_tileRot, row++, 1);
    auto tileChanged = [this] {
        if (!m_filling) setTile(m_tileW->value(), m_tileH->value());
    };
    connect(m_tileW, &QDoubleSpinBox::valueChanged, this, tileChanged);
    connect(m_tileH, &QDoubleSpinBox::valueChanged, this, tileChanged);
    connect(m_tileRot, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_filling) setTileRotation(v);
    });
    auto* buttons = new QHBoxLayout;
    m_moreMaps = new QToolButton(m_texBox);
    m_moreMaps->setObjectName(QStringLiteral("materialsMoreMaps"));
    m_moreMaps->setText(qtr("More Maps"));
    m_moreMaps->setCheckable(true);
    m_moreMaps->setArrowType(Qt::RightArrow);
    m_moreMaps->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_moreMaps->setAutoRaise(true);
    m_moreMaps->setToolTip(qtr("A normal map and a roughness map of your own"));
    m_clearTex = new QPushButton(qtr("Clear Images"), m_texBox);
    m_clearTex->setObjectName(QStringLiteral("materialsClearTextures"));
    m_clearTex->setToolTip(qtr("Takes the images away from the selected objects' material"));
    connect(m_clearTex, &QPushButton::clicked, this, [this] {
        const auto ids = selection();
        if (ids.empty() || !m_h.edit) return;
        m_h.edit(qtr("Clear Images"), [&](dn::Document& d) {
            for (const auto& kind : ml::textureKinds()) ml::setTexture(d, ids, kind, std::string(), std::string());
        });
        m_shownKey.clear();
        refresh();
    });
    buttons->addWidget(m_moreMaps);
    buttons->addStretch(1);
    buttons->addWidget(m_clearTex);
    g->addLayout(buttons, row++, 0, 1, 4);
    m_moreBox = new QWidget(m_texBox);
    m_moreBox->setObjectName(QStringLiteral("materialsMoreMapsBox"));
    auto* mg = new QGridLayout(m_moreBox);
    mg->setContentsMargins(0, 0, 0, 0);
    imageRow(mg, 0, QStringLiteral("NormalMap"), qtr("Normal map"), qtr("Choose..."), qtr("A normal map image of your own (bumps that catch the light)"));
    imageRow(mg, 1, QStringLiteral("RoughnessMap"), qtr("Roughness map"), qtr("Choose..."), qtr("A roughness map image of your own (white rough, black shiny)"));
    m_moreBox->setVisible(false);
    g->addWidget(m_moreBox, row++, 0, 1, 4);
    connect(m_moreMaps, &QToolButton::toggled, this, [this](bool on) {
        m_moreBox->setVisible(on);
        m_moreMaps->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    });
    outer->addWidget(m_texBox);
}

QPushButton* MaterialsPanel::textureButton(const QString& kind) const
{
    for (const auto& [k, b] : m_texButtons)
        if (k == kind) return b;
    return nullptr;
}

QLabel* MaterialsPanel::textureLabel(const QString& kind) const
{
    for (const auto& [k, l] : m_texLabels)
        if (k == kind) return l;
    return nullptr;
}

void MaterialsPanel::chooseTexture(const QString& kind)
{
    if (selection().empty() || !m_h.pickImage) return;
    const QString path = m_h.pickImage(kind == u"Map" ? qtr("Texture") : kind == u"NormalMap" ? qtr("Normal map") : qtr("Roughness map"));
    if (!path.isEmpty()) setTexture(kind, path);
}

void MaterialsPanel::setTexture(const QString& kind, const QString& path)
{
    const auto ids = selection();
    if (ids.empty() || !m_h.edit) return;
    const std::string folder = m_h.docFolder ? m_h.docFolder().toStdString() : std::string();
    int n = 0;
    m_h.edit(path.isEmpty() ? qtr("Clear Images") : qtr("Material Texture"),
             [&](dn::Document& d) { n = ml::setTexture(d, ids, kind.toStdString(), path.toStdString(), folder); });
    if (m_h.say && !path.isEmpty())
        m_h.say(QFileInfo(path).isFile() ? qtr("%1 object(s) get the image %2.", n, QFileInfo(path).fileName())
                                         : qtr("%1 object(s) get the image %2 (not found: the material keeps its colour).", n, path));
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::setTile(double w, double h)
{
    const auto ids = selection();
    if (ids.empty() || !m_h.edit) return;
    m_h.edit(qtr("Material Tile Size"), [&](dn::Document& d) { ml::setTile(d, ids, w, h); });
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::setTileRotation(double degrees)
{
    const auto ids = selection();
    if (ids.empty() || !m_h.edit) return;
    m_h.edit(qtr("Material Tile Rotation"), [&](dn::Document& d) { ml::setTileRotation(d, ids, degrees); });
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::showTextures(const std::vector<dn::ObjectId>& ids)
{
    m_texBox->setVisible(!ids.empty());
    if (ids.empty()) return;
    const dn::Object* first = m_doc.find(ids.front());
    if (!first) return;
    const ml::Textures t = ml::textures(*first);
    const std::string folder = m_h.docFolder ? m_h.docFolder().toStdString() : std::string();
    auto relOf = [&](const char* kind) {
        for (const auto& [k, v] : first->userStrings)
            if (k == std::string("material.") + kind + "Relative") return v;
        return std::string();
    };
    const std::pair<const char*, std::string> kinds[] = {{"Map", t.map}, {"NormalMap", t.normalMap}, {"RoughnessMap", t.roughnessMap}};
    QString mapFile;
    for (const auto& [kind, path] : kinds) {
        QLabel* l = textureLabel(QString::fromLatin1(kind));
        if (!l) continue;
        if (path.empty()) {
            l->setText(qtr("none"));
            l->setToolTip(QString());
            l->setStyleSheet(QStringLiteral("color: #888;"));
            continue;
        }
        const std::string found = ml::resolveTexture(path, relOf(kind), folder);
        const QString name = QFileInfo(QString::fromStdString(path)).fileName();
        l->setText(found.empty() ? qtr("%1 (missing)", name) : name);
        l->setToolTip(QString::fromStdString(found.empty() ? path : found));
        l->setStyleSheet(found.empty() ? QStringLiteral("color: #c0392b;") : QString());
        if (std::string(kind) == "Map") mapFile = QString::fromStdString(found);
    }
    if (!t.normalMap.empty() || !t.roughnessMap.empty()) m_moreMaps->setChecked(true);
    const bool any = t.any();
    m_tileW->setEnabled(any);
    m_tileH->setEnabled(any);
    m_tileRot->setEnabled(any);
    m_clearTex->setEnabled(any);
    m_tileW->setValue(t.tileW);
    m_tileH->setValue(t.tileH);
    m_tileRot->setValue(t.rotation);
    // The ball: the image on it (tinted by the colour), else the material's own look.
    const auto a = ml::assigned(m_doc, *first);
    const QColor tint = qcolour(m_doc.displayColor(*first));
    const QImage img = swatchImage(mapFile);
    m_preview->setVisible(any || a);
    if (!img.isNull())
        m_preview->setPixmap(texturedBall(img, tint, a ? a->metallic : 0, a ? a->roughness : 0.8, kBall, std::clamp(1.0 / t.tileW, 1.0, 6.0)));
    else if (a)
        m_preview->setPixmap(ball(tint, a->metallic, a->roughness, a->opacity < 0.95 ? 1 - a->opacity : 0, false, kBall));
}

std::vector<dn::ObjectId> MaterialsPanel::selection() const { return m_doc.selected(); }

// Card THREE-MAT3: the groups shown: open ones with their balls, a search showing only the balls it matches (every
// group with one open), the grid laid out again so the shown balls have no gaps.
void MaterialsPanel::showGroups()
{
    const QString q = m_search ? m_search->text().trimmed() : QString();
    for (Group& g : m_groups) {
        QStringList shown;
        for (const QString& id : g.ids) {
            const ml::Preset* p = ml::preset(id.toStdString());
            if (q.isEmpty() || (p && ml::matchesSearch(*p, q.toStdString(), qtr(p->name).toLower().toStdString() + " " + qtr(p->group).toLower().toStdString())))
                shown << id;
        }
        const bool open = q.isEmpty() ? g.head->isChecked() : !shown.isEmpty();
        g.head->setVisible(q.isEmpty() || !shown.isEmpty());
        g.head->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        g.body->setVisible(open);
        for (const QString& id : g.ids) {
            QToolButton* b = swatch(id);
            g.grid->removeWidget(b);
            b->setVisible(shown.contains(id));
        }
        int i = 0;
        for (const QString& id : shown) g.grid->addWidget(swatch(id), i / kColumns, i % kColumns, Qt::AlignLeft | Qt::AlignTop), ++i;
    }
}

void MaterialsPanel::filter(const QString& text)
{
    if (m_search && m_search->text() != text) m_search->setText(text);  // calls back here
    else showGroups();
}

QStringList MaterialsPanel::visibleSwatchIds() const
{
    QStringList out;
    for (const Group& g : m_groups)
        if (g.body->isVisibleTo(this))
            for (const QString& id : g.ids)
                if (const QToolButton* b = swatch(id); b && b->isVisibleTo(this)) out << id;
    return out;
}

QToolButton* MaterialsPanel::groupHeader(const QString& group) const
{
    for (const Group& g : m_groups)
        if (g.name == group) return g.head;
    return nullptr;
}

QImage MaterialsPanel::patternImage(const QString& kind, int size)
{
    QImage img(size, size, QImage::Format_RGB32);
    img.fill(QColor(235, 235, 235));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor joint(150, 150, 150), dark(110, 110, 110);
    std::uint32_t seed = 12345;
    auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return double(seed >> 8) / double(1u << 24); };
    const int n = size;
    if (kind == u"brick" || kind == u"rows" || kind == u"grid" || kind == u"boards") {
        const int bw = kind == u"grid" ? n / 4 : kind == u"boards" ? n : n / 2, bh = kind == u"grid" ? n / 4 : kind == u"boards" ? n / 6 : n / 8;
        p.fillRect(img.rect(), joint);
        for (int r = 0; r * bh < n; ++r)
            for (int c = -1; c * bw < n + bw; ++c) {
                const int x = c * bw + ((r % 2 && kind != u"grid") ? bw / 2 : 0), y = r * bh;
                const int g = int(215 + 40 * rnd());
                p.fillRect(QRect(x + 1, y + 1, bw - 2, bh - 2), QColor(g, g, g));
            }
    } else if (kind == u"stripes" || kind == u"brushed") {
        const int step = kind == u"brushed" ? 2 : n / 6;
        for (int x = 0; x < n; x += step) {
            const int g = kind == u"brushed" ? int(200 + 55 * rnd()) : 170;
            if (kind == u"brushed") p.fillRect(QRect(0, x, n, step), QColor(g, g, g));
            else p.fillRect(QRect(x, 0, std::max(1, n / 40), n), QColor(g, g, g));
        }
    } else if (kind == u"speckle" || kind == u"noise" || kind == u"dots" || kind == u"holes") {
        const bool dots = kind == u"dots" || kind == u"holes";
        const int count = dots ? 0 : kind == u"speckle" ? n * 3 : n;
        for (int i = 0; i < count; ++i) {
            const int g = kind == u"speckle" ? int(90 + 150 * rnd()) : int(205 + 40 * rnd());
            const double r = kind == u"speckle" ? 0.6 + 1.6 * rnd() : 2 + 5 * rnd();
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(g, g, g));
            p.drawEllipse(QPointF(rnd() * n, rnd() * n), r, r);
        }
        if (dots) {
            p.setPen(Qt::NoPen);
            p.setBrush(kind == u"holes" ? QColor(40, 40, 40) : QColor(255, 255, 255));
            const int step = n / 8;
            for (int y = 0; y <= n; y += step)
                for (int x = 0; x <= n; x += step) p.drawEllipse(QPointF(x + ((y / step) % 2 ? step / 2 : 0), y), step * 0.28, step * 0.28);
        }
    } else if (kind == u"mesh") {
        p.setPen(QPen(dark, 2));
        const int step = n / 5;
        for (int y = -step; y <= n + step; y += step / 2)
            for (int x = -step; x <= n + step; x += step) {
                const int ox = ((y / (step / 2)) % 2) ? step / 2 : 0;
                QPolygonF d;
                d << QPointF(x + ox - step * 0.4, y) << QPointF(x + ox, y - step * 0.22) << QPointF(x + ox + step * 0.4, y) << QPointF(x + ox, y + step * 0.22);
                p.drawPolygon(d);
            }
    } else if (kind == u"veins" || kind == u"bands" || kind == u"wood") {
        p.setPen(QPen(kind == u"veins" ? QColor(170, 170, 170) : QColor(190, 190, 190), kind == u"wood" ? 2 : 1.2));
        for (int i = 0; i < (kind == u"veins" ? 5 : 12); ++i) {
            QPainterPath path;
            const double y0 = rnd() * n;
            path.moveTo(0, y0);
            for (int x = 0; x <= n; x += n / 8) path.lineTo(x, y0 + (kind == u"veins" ? (rnd() - 0.5) * n * 0.3 : (rnd() - 0.5) * 3));
            p.drawPath(path);
        }
    }
    return img;
}

QPixmap MaterialsPanel::presetBall(const dn::matlib::Preset& p, int size, qreal dpr)
{
    const QColor c(QString::fromUtf8(p.colour));
    const QString kind = QString::fromUtf8(p.pattern ? p.pattern : "");
    if (kind.isEmpty() || p.transmission > 0 || p.emissive) return ball(c, p.metallic, p.roughness, p.transmission, p.emissive, size, dpr);
    return texturedBall(patternImage(kind, 64), c, p.metallic, p.roughness, size, 1, dpr);
}

QToolButton* MaterialsPanel::swatch(const QString& id) const
{
    for (const auto& [k, b] : m_swatches)
        if (k == id) return b;
    return nullptr;
}

QStringList MaterialsPanel::swatchIds() const
{
    QStringList out;
    for (const auto& [k, b] : m_swatches) out << k;
    return out;
}

QSlider* MaterialsPanel::slider(const QString& key) const
{
    for (const auto& [k, s] : m_sliders)
        if (k == key) return s;
    return nullptr;
}

void MaterialsPanel::applyPreset(const QString& id)
{
    m_picked = id;
    const auto ids = selection();
    if (ids.empty()) {
        if (m_h.say) m_h.say(qtr("No objects selected: Apply to Layer gives %1 to a layer.", id));
        refresh();
        return;
    }
    if (id.startsWith(QStringLiteral("saved:"))) {
        if (m_h.applySaved) m_h.applySaved(id.mid(6), ids);
    } else if (const ml::Preset* p = ml::preset(id.toStdString())) {
        if (m_h.edit) m_h.edit(qtr("Material %1", qtr(p->name)), [&](dn::Document& d) { ml::assign(d, ids, *p); });
        if (m_h.say) m_h.say(qtr("%1 object(s) get %2.", int(ids.size()), qtr(p->name)));
    }
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::applyToLayer(const QString& id, int layer)
{
    if (layer < 0 || layer >= int(m_doc.layers().size())) return;
    const auto ids = ml::onLayer(m_doc, layer);
    const QString layerName = QString::fromStdString(m_doc.layers()[size_t(layer)].name);
    if (ids.empty()) {
        if (m_h.say) m_h.say(qtr("Layer %1 has no objects.", layerName));
        return;
    }
    if (id.startsWith(QStringLiteral("saved:"))) {
        if (m_h.applySaved) m_h.applySaved(id.mid(6), ids);
    } else if (const ml::Preset* p = ml::preset(id.toStdString())) {
        if (m_h.edit) m_h.edit(qtr("Material %1", qtr(p->name)), [&](dn::Document& d) { ml::assign(d, ids, *p); });
        if (m_h.say) m_h.say(qtr("%1 object(s) on layer %2 get %3.", int(ids.size()), layerName, qtr(p->name)));
    }
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::removeMaterial()
{
    const auto ids = selection();
    if (ids.empty()) return;
    int n = 0;
    if (m_h.edit) m_h.edit(qtr("Remove Material"), [&](dn::Document& d) { n = ml::remove(d, ids); });
    if (m_h.say) m_h.say(qtr("%1 object(s) back to the automatic material.", n));
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::sliderMoved(const QString& key, int value)
{
    const auto ids = selection();
    if (ids.empty() || !m_h.edit) return;
    m_h.edit(qtr("Material %1", qtr(key.toUtf8().constData())),
             [&](dn::Document& d) { ml::setValue(d, ids, key.toStdString(), value / 100.0); });
}

void MaterialsPanel::setColour(const QColor& c)
{
    const auto ids = selection();
    if (ids.empty() || !c.isValid() || !m_h.edit) return;
    m_h.edit(qtr("Material Colour"), [&](dn::Document& d) { ml::setColour(d, ids, oncolour(c)); });
    m_shownKey.clear();
    refresh();
}

void MaterialsPanel::pickColour()
{
    const auto ids = selection();
    if (ids.empty()) return;
    const dn::Object* o = m_doc.find(ids.front());
    const QColor start = o ? qcolour(m_doc.displayColor(*o)) : QColor(Qt::gray);
    setColour(QColorDialog::getColor(start, this, qtr("Material colour")));
}

void MaterialsPanel::fillSaved()
{
    std::vector<Saved> saved = m_h.saved ? m_h.saved() : std::vector<Saved>{};
    std::string key;
    for (const Saved& s : saved) key += s.key.toStdString() + "|" + s.name.toStdString() + "|" + s.colour.toStdString() + "|" + s.map.toStdString() + ";";
    m_savedBox->setVisible(!saved.empty());
    if (!m_savedKey.empty() && key == m_savedKey) return;
    m_savedKey = key;
    m_swatches.erase(std::remove_if(m_swatches.begin(), m_swatches.end(), [](const auto& kv) { return kv.first.startsWith(QStringLiteral("saved:")); }),
                     m_swatches.end());
    while (QLayoutItem* it = m_savedGrid->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    int i = 0;
    for (const Saved& s : saved) {
        const QImage img = swatchImage(s.map);
        addSwatch(m_savedGrid, i++, QStringLiteral("saved:") + s.key, s.name,
                  !img.isNull() ? texturedBall(img, QColor(s.colour), s.metallic, s.roughness, kBall)
                                : ball(QColor(s.colour), s.metallic, s.roughness, s.opacity < 0.95 ? 1 - s.opacity : 0, false, kBall));
    }
    m_savedBox->setVisible(!saved.empty());
    if (m_savedKey.empty()) m_savedKey = "-";  // read once (an empty library too)
}

void MaterialsPanel::showSelection()
{
    const auto ids = selection();
    const std::string sum = ml::summary(m_doc, ids);
    m_filling = true;
    bool controls = false;
    if (ids.empty()) {
        m_current->setText(qtr("Selection: nothing selected"));
    } else if (sum == "mixed") {
        m_current->setText(qtr("Selection: %1 objects, mixed materials", int(ids.size())));
        // Controls still edit the ones that have a material.
        for (auto id : ids)
            if (const dn::Object* o = m_doc.find(id); o && ml::assigned(m_doc, *o)) controls = true;
    } else if (sum == "none") {
        const QString chosen = m_h.autoName ? m_h.autoName(ids) : QString();
        m_current->setText(chosen.isEmpty() ? qtr("Selection: Automatic") : qtr("Selection: Automatic: %1", chosen));
    } else {
        const ml::Preset* p = ml::preset(sum);
        m_current->setText(qtr("Selection: %1", p ? qtr(p->name) : QString::fromStdString(sum)));
        controls = true;
    }
    m_controls->setVisible(controls);
    m_remove->setEnabled(sum != "none" && !ids.empty());
    m_save->setEnabled(controls && ids.size() >= 1);
    if (controls) {
        const dn::Object* first = nullptr;
        for (auto id : ids)
            if (const dn::Object* o = m_doc.find(id); o && ml::assigned(m_doc, *o)) {
                first = o;
                break;
            }
        if (first) {
            const auto a = *ml::assigned(m_doc, *first);
            auto same = [&](auto get) {
                for (auto id : ids)
                    if (const dn::Object* o = m_doc.find(id))
                        if (const auto b = ml::assigned(m_doc, *o); b && std::abs(get(*b) - get(a)) > 1e-6) return false;
                return true;
            };
            const double vals[3] = {a.roughness, a.metallic, a.opacity};
            const bool sameVals[3] = {same([](const ml::Assigned& x) { return x.roughness; }),
                                      same([](const ml::Assigned& x) { return x.metallic; }),
                                      same([](const ml::Assigned& x) { return x.opacity; })};
            for (size_t i = 0; i < m_sliders.size(); ++i) {
                m_sliders[i].second->setValue(int(std::lround(vals[i] * 100)));
                m_values[i].second->setText(sameVals[i] ? QString::number(vals[i], 'f', 2) : qtr("mixed"));
            }
            const QColor c = qcolour(a.colour);
            m_colour->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: 1px solid #888; }").arg(c.name()));
            m_colour->setToolTip(c.name());
        }
    }
    // The layer list: every layer, the selection's own first chosen.
    int selLayer = -1;
    if (!ids.empty())
        if (const dn::Object* o = m_doc.find(ids.front())) selLayer = o->layer;
    const int keep = m_layer->currentData().isValid() ? m_layer->currentData().toInt() : -1;
    m_layer->clear();
    const auto& layers = m_doc.layers();
    for (size_t i = 0; i < layers.size(); ++i) m_layer->addItem(QString::fromStdString(layers[i].name), int(i));
    const int want = selLayer >= 0 ? selLayer : keep;
    if (want >= 0) m_layer->setCurrentIndex(m_layer->findData(want));
    showTextures(ids);
    m_filling = false;
}

void MaterialsPanel::refresh()
{
    // What it shows: the selection, its materials, the layers. Skipped when nothing of it changed.
    std::string key;
    for (auto id : selection()) {
        key += std::to_string(id) + ":";
        if (const dn::Object* o = m_doc.find(id)) {
            if (const auto a = ml::assigned(m_doc, *o))
                key += a->name + "/" + std::to_string(a->metallic) + "/" + std::to_string(a->roughness) + "/" + std::to_string(a->opacity) +
                       "/" + ml::hexOf(a->colour);
            key += "@" + std::to_string(o->layer);
            for (const auto& [k, v] : o->userStrings)
                if (k.rfind("material.", 0) == 0 && k != ml::kName) key += "|" + k + "=" + v;
        }
        key += ";";
    }
    key += "#";
    for (const auto& l : m_doc.layers()) key += l.name + ";";
    if (key == m_shownKey) return;
    m_shownKey = key;
    showSelection();
}

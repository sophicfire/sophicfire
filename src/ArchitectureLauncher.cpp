// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): the Architecture window, a grid of cards for
// batch 45's tools. Each card is painted by itself (thumbnail, a tag, the title in both languages, one sentence) so the
// grid stays even whatever the text; it is a button (objectName archCard_<key>) so the control channel can press it.
#include "FloatAboveMain.h"
#include "ArchitectureLauncher.h"

#include <QAbstractButton>
#include <QFile>
#include <QGridLayout>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScrollArea>
#include <QVBoxLayout>

#include "Language.h"

namespace {

bool chinese() { return dn::currentLanguage() == u"zh_CN"; }

}  // namespace

const std::vector<ArchCard>& archCards()
{
    // Our own words. Node cards open the example of that key (data/node_examples); command cards run the action.
    static const std::vector<ArchCard> cards = {
        {"roofs", "buildings", false, "arch_roofs_l", {}, "Hip and gable roofs", "四坡和双坡屋顶",
         "Any plan outline gets hip, gable or flat-topped roofs from its straight skeleton.",
         "任意平面轮廓按直骨架出四坡、双坡或平顶屋顶。", "45A"},
        {"tower", "buildings", false, "arch_building_tower", {}, "Tower from a mass", "体块变塔楼",
         "One box becomes a point tower by rule: storeys, core, balconies, setbacks and roof.",
         "一个体块按规则变成点式住宅：楼层、核心筒、阳台、退台和屋顶。", "45C"},
        {"office", "buildings", false, "arch_building_office", {}, "Office slab from a mass", "体块变办公楼",
         "A slab office by rule, with curtain wall bays, a tall lobby storey and a parapet.",
         "按规则出板式办公楼：幕墙开间、挑高的首层大堂和女儿墙。", "45C"},
        {"perimeter_block", "buildings", false, "arch_building_block", {}, "Perimeter block", "街坊整片出楼",
         "From streets to lots to buildings: shops below, homes above, a courtyard inside.",
         "从街道到地块到建筑：底层商铺，上面住宅，中间内院。", "45B · 45C"},
        // Card 49F: the styles (batch 49): the selected masses in several styles side by side, then ArchStyle makes the one
        // chosen.
        {"style", "buildings", true, "tools.arch_style_sheet", "ArchStyleSheet", "Architectural style", "建筑风格",
         "Over 200 styles and architects: tick a few, compare them on the same masses, build the one you pick.",
         "两百多种风格和建筑师：勾几个，在同一体块上对比，挑中的做进模型。", "49"},
        // Card 61D: the form languages (batch 61) beside the styles: one window, the same way.
        {"form_style", "buildings", true, "tools.form_style", "FormStyle", "Form language", "造型语言",
         "Hard surface, organic hard surface, sculpture, designers and sculptors: tick a few, compare them on one shape, build the one you pick.",
         "硬表面、有机硬表面、雕塑、设计师和雕塑家：勾几个，在同一形体上对比，挑中的做进模型。", "61"},
        {"components", "buildings", false, "arch_components_50e", {}, "One window, three hosts", "一个窗型，三处宿主",
         "One window type on a box wall, a curved facade and a roof: change its frame or the curve and all three follow.",
         "同一个窗型落在方盒墙、曲面立面和坡屋顶上：改框宽或曲面，三处一起跟着变。", "50E"},

        {"streets_lots", "sites", false, "urban_blocks_lots", {}, "Streets, blocks and lots", "街道、街区和地块",
         "Road centre lines cut the land into blocks, lots and footprints, three ways to compare.",
         "道路中线把地切成街区、地块和建筑轮廓，三种细分方式可以比较。", "45B"},
        {"hillside", "sites", false, "terrain_hillside_pad", {}, "Hillside pads", "山地台地",
         "A level pad graded into a slope with cut and fill banks, a road and trees by slope.",
         "在坡地上平出台地，带挖填边坡、一条路和按坡度撒的树。", "45D"},
        {"terrain_presets", "sites", false, "recipe_terrain_presets", {}, "Terrain presets", "地形预设",
         "Hills, a valley, an island or a river valley from one node, with contours and water.",
         "一个节点出山丘、山谷、海岛或河谷，带等高线和水面。", "45F"},
        {"import_map", "sites", true, "file.import_osm", "ImportOSM", "Import a map", "导入地图",
         "An OpenStreetMap file you downloaded becomes site context: buildings, roads, water, green.",
         "把你下载的 OpenStreetMap 文件变成场地环境：建筑、道路、水和绿地。", "45E"},

        {"tensile_canopy", "structures", false, "recipe_tensile_canopy", {}, "Tensile canopy", "张拉膜",
         "A saddle membrane found by form-finding, with edge cables, masts and back stays.",
         "找形得到的马鞍形膜，带边索、桅杆和后拉索。", "45F"},
        {"inflatable", "structures", false, "recipe_inflatable_pavilion", {}, "Inflatable pavilion", "充气亭",
         "A membrane blown up over a round or petal outline, lifted on arches at the doors.",
         "圆形或花瓣形轮廓上的充气膜，门洞处由拱架托起。", "45F"},
        {"kinetic_facade", "structures", false, "recipe_kinetic_facade", {}, "Kinetic facade", "动态立面",
         "Folding, sliding or spring-hung panels that open and close with one slider.",
         "折叠、推拉或弹簧翻板，一个滑块控制开合。", "45F"},
        {"facade_tiles", "structures", false, "recipe_tiles_facade", {}, "Facade tiling", "立面拼块",
         "Windows, balconies and shopfronts placed by adjacency rules, a new mix for each seed.",
         "窗、阳台和店面按邻接规则拼出来，换一个种子换一种组合。", "45F"},

        {"paving_tiles", "landscape", false, "recipe_tiles_paving", {}, "Paving tiling", "铺地拼块",
         "Stone, lawn, planters and tree pits tiled by rules into a landscape plan.",
         "石材、草地、种植池和树池按规则拼成景观铺地。", "45F"},
        {"density_brush", "landscape", true, "mesh.scatter_brush", "ScatterBrush", "Density brush", "密度笔刷",
         "Paint on a site mesh where trees and people go, then scatter them by it.",
         "在场地网格上画出树和人该在哪里，再按画的密度撒上去。", "45F"},
        {"exploded_assembly", "landscape", true, "drafting.exploded_assembly", "ExplodedAssembly", "Exploded assembly", "爆炸装配图",
         "The selected parts pulled apart into an exploded axonometric, each with its name.",
         "把选中的构件拉开成爆炸轴测图，每件标上名字。", "45F"},
    };
    return cards;
}

const ArchCard* findArchCard(const QString& key)
{
    for (const ArchCard& c : archCards())
        if (c.key.compare(key, Qt::CaseInsensitive) == 0) return &c;
    return nullptr;
}

QJsonArray archCardsJson()
{
    QJsonArray a;
    for (const ArchCard& c : archCards())
        a.append(QJsonObject{{"key", c.key},
                             {"section", c.section},
                             {"kind", c.command ? "command" : "example"},
                             {"opens", c.command ? c.commandName : c.target},
                             {"title", c.title},
                             {"title_zh", c.titleZh},
                             {"what", c.line},
                             {"batch", c.batch}});
    return a;
}

QString archSectionTitle(const QString& section)
{
    if (section == u"buildings") return qtr("Buildings");
    if (section == u"sites") return qtr("Sites and ground");
    if (section == u"structures") return qtr("Structures and facades");
    if (section == u"landscape") return qtr("Landscape and drawings");
    return section;
}

namespace {

// One card: drawn by itself so every card has the same size and rhythm.
class ArchCardButton : public QAbstractButton {
public:
    ArchCardButton(const ArchCard& card, QWidget* parent) : QAbstractButton(parent), m_card(card)
    {
        setObjectName(QStringLiteral("archCard_") + card.key);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(kW, kH);
        setAttribute(Qt::WA_Hover);
        const bool zh = chinese();
        setText(zh ? card.titleZh : card.title);
        setAccessibleName(card.title + QStringLiteral(" / ") + card.titleZh);
        setToolTip(card.command ? qtr("A tool: opens its own window or starts %1. No node graph.", card.commandName)
                                : qtr("Opens the example graph in the node editor: change its sliders and handles."));
        QPixmap p(QStringLiteral(":/arch_launcher/%1.png").arg(card.key));
        m_thumb = p;
    }
    bool hasThumbnail() const { return !m_thumb.isNull(); }

    static constexpr int kW = 236, kH = 290, kThumbH = 148;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QPalette& pal = palette();
        const bool dark = pal.color(QPalette::Window).lightness() < 128;
        const bool hot = underMouse() || hasFocus();
        const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
        const qreal rad = 9;
        QPainterPath card;
        card.addRoundedRect(r, rad, rad);
        // A soft shadow under a hovered card.
        if (hot) {
            for (int i = 1; i <= 3; ++i) {
                QPainterPath s;
                s.addRoundedRect(r.translated(0, i * 0.6), rad, rad);
                p.fillPath(s, QColor(0, 0, 0, dark ? 30 : 10));
            }
        }
        p.fillPath(card, dark ? QColor(44, 46, 50) : QColor(255, 255, 255));
        // The thumbnail, on white (the diagrams' paper) with the card's top corners.
        const QRectF tr(r.left(), r.top(), r.width(), kThumbH);
        p.save();
        p.setClipPath(card);
        p.fillRect(tr, QColor(250, 250, 248));
        if (!m_thumb.isNull()) {
            const QSizeF s = QSizeF(m_thumb.size()).scaled(tr.size(), Qt::KeepAspectRatioByExpanding);
            const QRectF dst(tr.center().x() - s.width() / 2, tr.center().y() - s.height() / 2, s.width(), s.height());
            p.drawPixmap(dst, m_thumb, QRectF(m_thumb.rect()));
        }
        p.setPen(QPen(QColor(0, 0, 0, 22), 1));
        p.drawLine(QPointF(tr.left(), tr.bottom()), QPointF(tr.right(), tr.bottom()));
        p.restore();
        // The tag: what clicking does, in a word (the user, 2026-11-29: the batch numbers and the red mark only puzzled).
        // Node graph: opens an example in the node editor; Tool: opens its own window or starts the command.
        QFont tagFont = font();
        tagFont.setPointSizeF(font().pointSizeF() * 0.78);
        tagFont.setWeight(QFont::DemiBold);
        p.setFont(tagFont);
        const QString tag = m_card.command ? qtr("Tool") : qtr("Node graph");
        const QFontMetricsF tm(tagFont);
        // In the card's foot, under the sentence (on the picture it covered the drawing).
        const QRectF pill(r.left() + 13, r.bottom() - 12 - (tm.height() + 5), tm.horizontalAdvance(tag) + 14, tm.height() + 5);
        QPainterPath pp;
        pp.addRoundedRect(pill, pill.height() / 2, pill.height() / 2);
        p.fillPath(pp, m_card.command ? QColor(23, 25, 28, 225) : (dark ? QColor(70, 73, 78) : QColor(236, 236, 232)));
        p.setPen(QPen(Qt::transparent, 0.8));
        p.drawPath(pp);
        p.setPen(m_card.command || dark ? QColor(255, 255, 255) : QColor(23, 25, 28));
        p.drawText(pill, Qt::AlignCenter, tag);
        // The titles and the sentence.
        const bool zh = chinese();
        const qreal x = r.left() + 14, w = r.width() - 28;
        qreal y = tr.bottom() + 11;
        QFont titleFont = font();
        titleFont.setPointSizeF(font().pointSizeF() * 1.12);
        titleFont.setWeight(QFont::DemiBold);
        p.setFont(titleFont);
        p.setPen(pal.color(QPalette::Text));
        const QFontMetricsF fm1(titleFont);
        p.drawText(QRectF(x, y, w, fm1.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fm1.elidedText(zh ? m_card.titleZh : m_card.title, Qt::ElideRight, w));
        y += fm1.height() + 1;
        QFont otherFont = font();
        otherFont.setPointSizeF(font().pointSizeF() * 0.86);
        p.setFont(otherFont);
        const QFontMetricsF fm2(otherFont);
        QColor soft = pal.color(QPalette::Text);
        soft.setAlphaF(0.48);
        p.setPen(soft);
        p.drawText(QRectF(x, y, w, fm2.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fm2.elidedText(zh ? m_card.title : m_card.titleZh, Qt::ElideRight, w));
        y += fm2.height() + 7;
        QFont lineFont = font();
        lineFont.setPointSizeF(font().pointSizeF() * 0.92);
        p.setFont(lineFont);
        QColor body = pal.color(QPalette::Text);
        body.setAlphaF(0.78);
        p.setPen(body);
        p.drawText(QRectF(x, y, w, pill.top() - y - 4), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, zh ? m_card.lineZh : m_card.line);
        // The outline last, darker when hovered or focused.
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(hot ? (dark ? QColor(220, 222, 226) : QColor(23, 25, 28)) : (dark ? QColor(70, 73, 78) : QColor(0, 0, 0, 34)), hot ? 1.4 : 1.0));
        p.drawPath(card);
    }

private:
    ArchCard m_card;
    QPixmap m_thumb;
};

}  // namespace

ArchitectureLauncher::ArchitectureLauncher(QWidget* parent, std::function<void(const ArchCard&)> open)
    : QDialog(parent, kFloatAboveMain), m_open(std::move(open))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("archLauncher"));
    setWindowTitle(qtr("Architecture tools"));
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("archLauncherScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("archLauncherPage"));
    page->setAutoFillBackground(true);
    QPalette pp = page->palette();
    pp.setColor(QPalette::Window, dark ? QColor(30, 31, 34) : QColor(243, 243, 240));
    page->setPalette(pp);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(28, 24, 28, 28);
    v->setSpacing(0);

    auto* title = new QLabel(qtr("Architecture tools"), page);
    title->setObjectName(QStringLiteral("archLauncherTitle"));
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.7);
    tf.setWeight(QFont::Bold);
    title->setFont(tf);
    v->addWidget(title);
    auto* sub = new QLabel(qtr("Procedural tools for buildings, sites and landscape. A Node graph card opens its example in the node editor, "
                               "where the sliders and the handles in the views change it; a Tool card opens its own window or starts it."),
                           page);
    sub->setObjectName(QStringLiteral("archLauncherIntro"));
    sub->setWordWrap(true);
    QPalette sp = sub->palette();
    QColor sc = sp.color(QPalette::WindowText);
    sc.setAlphaF(0.62);
    sp.setColor(QPalette::WindowText, sc);
    sub->setPalette(sp);
    v->addSpacing(4);
    v->addWidget(sub);

    constexpr int kColumns = 4;
    QString section;
    QGridLayout* grid = nullptr;
    int at = 0;
    for (const ArchCard& c : archCards()) {
        if (c.section != section) {
            section = c.section;
            v->addSpacing(22);
            auto* head = new QLabel(archSectionTitle(section).toUpper(), page);
            head->setObjectName(QStringLiteral("archSection_") + section);
            QFont hf = head->font();
            hf.setPointSizeF(hf.pointSizeF() * 0.86);
            hf.setWeight(QFont::DemiBold);
            hf.setLetterSpacing(QFont::PercentageSpacing, 108);
            head->setFont(hf);
            QPalette hp = head->palette();
            QColor hc = hp.color(QPalette::WindowText);
            hc.setAlphaF(0.55);
            hp.setColor(QPalette::WindowText, hc);
            head->setPalette(hp);
            v->addWidget(head);
            v->addSpacing(8);
            grid = new QGridLayout;
            grid->setHorizontalSpacing(16);
            grid->setVerticalSpacing(16);
            grid->setContentsMargins(0, 0, 0, 0);
            v->addLayout(grid);
            at = 0;
        }
        auto* b = new ArchCardButton(c, page);
        grid->addWidget(b, at / kColumns, at % kColumns, Qt::AlignLeft | Qt::AlignTop);
        ++at;
        const ArchCard card = c;
        connect(b, &QAbstractButton::clicked, this, [this, card] {
            if (m_open) m_open(card);
        });
    }
    for (auto* g : page->findChildren<QGridLayout*>()) g->setColumnStretch(kColumns, 1);
    v->addStretch(1);
    scroll->setWidget(page);
    outer->addWidget(scroll);
    const int w = 28 * 2 + kColumns * ArchCardButton::kW + (kColumns - 1) * 16 + 18;
    resize(w, 800);
    setMinimumWidth(ArchCardButton::kW + 80);
}

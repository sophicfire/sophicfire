// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// UI placement card (docs/commands/ui_placement.md): the Live and Cloth tabs in their places with their buttons, the
// new menu items running the right commands, WhereIs finding them, and every new icon present, drawn from its own SVG
// (not the placeholder) with ink and the red accent in it. DNURBS_ICON_SHEET=<png> also writes a sheet of the new icons
// at 24, 48 (2x) and 96 px, to judge them by eye.
// Called from the panel tests' main (tests/test_layers_panel.cpp); DNURBS_PANEL_UI_PLACEMENT=1 runs it alone.
#include <QApplication>
#include <QFile>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "PlaceholderIcon.h"
#include "Registry.h"
#include "WhereIs.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_ui_placement.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

// The icons this card added (tools/icons/make_ui_placement_icons.py).
const QStringList kIcons = {
    QStringLiteral("tools.add_modifier"),   QStringLiteral("tools.edit_modifiers"), QStringLiteral("tools.collapse_modifiers"),
    QStringLiteral("tools.make_unique"),    QStringLiteral("tools.sel_references"), QStringLiteral("tools.add_field"),
    QStringLiteral("tools.edit_field"),     QStringLiteral("tools.cloner"),         QStringLiteral("tools.edit_cloner"),
    QStringLiteral("tools.bake_cloner"),    QStringLiteral("tools.pattern"),        QStringLiteral("tools.seam"),
    QStringLiteral("tools.pattern_segment"), QStringLiteral("tools.arrange_pieces"), QStringLiteral("view.pattern_view"),
    QStringLiteral("file.export_gltf"),     QStringLiteral("file.export_usd"),      QStringLiteral("file.live_export"),
    QStringLiteral("edit.save_as_asset"),   QStringLiteral("window.asset_library"), QStringLiteral("tools.form_style"),
    QStringLiteral("file.read_music"),  // card 64B
    QStringLiteral("tools.cloth_sim"),  // card 63B
    QStringLiteral("tools.cloth_bake"), QStringLiteral("tools.cloth_stretch_map"), QStringLiteral("tools.patterns_out"),  // card 63C
    QStringLiteral("subd.knife"), QStringLiteral("subd.knife_project"),  // Knife card (docs/commands/knife.md)
    QStringLiteral("tools.arch_move"),  // card 65B
    QStringLiteral("tools.image_to_3d"),  // card I3D
    QStringLiteral("render.render_window"),  // card THREE-RENDER
    QStringLiteral("render.presentation_board"),  // card SHOW-BOARD
    QStringLiteral("panel.materials"),  // card THREE-MAT2
    // Card 58E: the Tracery tab
    QStringLiteral("curve.tracery"), QStringLiteral("curve.tracery_drawing"), QStringLiteral("curve.tracery_field"),
    QStringLiteral("curve.tracery_map"), QStringLiteral("curve.tracery_solid"), QStringLiteral("curve.arch"), QStringLiteral("curve.volute"),
    QStringLiteral("curve.moulding"),
};

// The command items of a menu, in order (separators as "-", submenus as "menu:<id>").
QStringList itemsOf(const Registry& reg, const QString& menuId, bool full = false)
{
    QStringList out;
    if (const Menu* m = full ? reg.layoutMenu(menuId) : reg.menu(menuId))
        for (const MenuItem& it : m->items)
            out << (it.kind == MenuItem::Separator ? QStringLiteral("-")
                    : it.kind == MenuItem::Submenu ? QStringLiteral("menu:") + it.target
                                                   : it.target);
    return out;
}

bool hasPlace(const QVector<WherePlace>& ps, const QString& text)
{
    for (const auto& p : ps)
        if (p.text == text) return true;
    return false;
}

QImage render(const QString& id, int px)
{
    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QSvgRenderer svg(QStringLiteral(DNURBS_SOURCE_DIR "/assets/icons/%1.svg").arg(id));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    svg.render(&p, QRectF(0, 0, px, px));
    return img;
}

void sheet(const char* path)
{
    const int cols = 7, cell = 190, rows = int((kIcons.size() + cols - 1) / cols);
    QImage img(cols * cell, rows * cell, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(0xF4, 0xF4, 0xF2));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font = p.font();
    font.setPixelSize(12);
    p.setFont(font);
    for (int i = 0; i < kIcons.size(); ++i) {
        const int x = (i % cols) * cell, y = (i / cols) * cell;
        p.fillRect(QRect(x + 4, y + 4, cell - 8, cell - 8), Qt::white);
        p.drawImage(QPoint(x + 12, y + 14), render(kIcons[i], 24));    // as on a toolbar
        p.drawImage(QPoint(x + 12, y + 48), render(kIcons[i], 48));    // 2x, a Retina toolbar
        p.drawImage(QPoint(x + 74, y + 14), render(kIcons[i], 104));   // large, to judge the drawing
        p.setPen(QColor(0x17, 0x19, 0x1C));
        p.drawText(QRect(x + 8, y + cell - 40, cell - 16, 34), Qt::AlignLeft | Qt::TextWordWrap, kIcons[i]);
    }
    p.end();
    img.save(QString::fromLocal8Bit(path));
    std::printf("  icon sheet written to %s\n", path);
}
}  // namespace

void uiPlacementChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    Registry reg;
    QString error;
    CHECK(reg.load(QStringLiteral(DNURBS_SOURCE_DIR "/registry"), &error));

    // 1: the two tabs, right after Generative and Balloon.
    const QStringList tabs = reg.layout().toolbarTabs;
    CHECK(tabs.indexOf(QStringLiteral("tb.live")) == tabs.indexOf(QStringLiteral("tb.generative")) + 1);
    // The user, 2026-12-10: the Cloth and Vehicles tabs are off the tab bar while clothing and vehicles are paused; their
    // toolbars, menus and commands stay.
    CHECK(!tabs.contains(QStringLiteral("tb.cloth")) && !tabs.contains(QStringLiteral("tb.vehicle")));
    const Toolbar* live = reg.toolbar(QStringLiteral("tb.live"));
    CHECK(live && live->label == u"Live");
    if (live) {
        QStringList lefts, rights, gaps;
        for (const auto& b : live->buttons) {
            lefts << b.left;
            rights << b.right;
            if (b.separatorBefore) gaps << b.left;
        }
        CHECK(lefts == (QStringList{QStringLiteral("tools.add_modifier"), QStringLiteral("tools.edit_modifiers"),
                                    QStringLiteral("tools.make_unique"), QStringLiteral("tools.add_field"),
                                    QStringLiteral("tools.edit_field"), QStringLiteral("tools.cloner"),
                                    QStringLiteral("tools.edit_cloner"),
                                    // card BASE: the base surface's three after the cloners
                                    QStringLiteral("tools.conform_to"), QStringLiteral("tools.form_handle"),
                                    QStringLiteral("tools.fit_base"),
                                    // card CAGE: the cage from a table of sections after them
                                    QStringLiteral("tools.section_cage"), QStringLiteral("tools.run_generator")}));
        CHECK(rights.contains(QStringLiteral("tools.collapse_modifiers")) && rights.contains(QStringLiteral("tools.sel_references")) &&
              rights.contains(QStringLiteral("tools.bake_cloner")));
        CHECK(gaps == (QStringList{QStringLiteral("tools.add_field"), QStringLiteral("tools.cloner")}));  // three groups
    }
    // Card 58E: the user dropped clothing and vehicles (2026-12-11): their toolbars are not shown at all (every button's
    // command is hidden, data/mcp/paused_domains.json hidden_in_ui); the layout file keeps them.
    CHECK(!reg.toolbar(QStringLiteral("tb.cloth")) && !reg.toolbar(QStringLiteral("tb.vehicle")));
    const Toolbar* cloth = reg.layoutToolbar(QStringLiteral("tb.cloth"));
    CHECK(cloth && cloth->label == u"Cloth");
    if (cloth) {
        QStringList lefts;
        for (const auto& b : cloth->buttons) lefts << b.left;
        CHECK(lefts == (QStringList{QStringLiteral("tools.pattern"), QStringLiteral("tools.seam"), QStringLiteral("tools.pattern_segment"),
                                    QStringLiteral("tools.arrange_pieces"), QStringLiteral("tools.cloth_sim"),  // card 63B
                                    QStringLiteral("tools.cloth_bake"), QStringLiteral("tools.cloth_stretch_map"),
                                    QStringLiteral("tools.patterns_out"),  // card 63C
                                    QStringLiteral("tools.mannequin"), QStringLiteral("tools.fabric"),  // card 68A
                                    QStringLiteral("view.pattern_view")}));
    }

    // 2: the menus, in their places, each item running its command.
    const QStringList file = itemsOf(reg, QStringLiteral("menu.file"));
    const int ex = file.indexOf(QStringLiteral("file.export_with_origin"));
    CHECK(ex >= 0 && file.mid(ex + 1, 3) == (QStringList{QStringLiteral("file.export_gltf"), QStringLiteral("file.export_usd"),
                                                         QStringLiteral("file.live_export")}));
    // Card 64B: File > Read Music... right after Import....
    CHECK(file.indexOf(QStringLiteral("file.read_music")) == file.indexOf(QStringLiteral("file.import")) + 1 && file.indexOf(QStringLiteral("file.import")) >= 0);
    // Cards THREE-RENDER, SHOW-BOARD: Render > Render Window..., Presentation Board... first, a separator after them, shown.
    const QStringList renderMenu = itemsOf(reg, QStringLiteral("menu.render"));
    CHECK(renderMenu.size() >= 3 && renderMenu.mid(0, 3) == (QStringList{QStringLiteral("render.render_window"), QStringLiteral("render.presentation_board"), QStringLiteral("-")}));
    CHECK(!reg.isHiddenInUi(QStringLiteral("render.render_window")));
    const QStringList edit = itemsOf(reg, QStringLiteral("menu.edit"));
    CHECK(edit.indexOf(QStringLiteral("edit.save_as_asset")) == edit.indexOf(QStringLiteral("edit.properties")) + 1);
    const QStringList tools = itemsOf(reg, QStringLiteral("menu.tools"));
    const int lm = tools.indexOf(QStringLiteral("menu:menu.tools_live_modeling"));
    CHECK(lm > 0 && tools.mid(lm, 3) == (QStringList{QStringLiteral("menu:menu.tools_live_modeling"), QStringLiteral("tools.form_style"),
                                                     QStringLiteral("tools.image_to_3d")}));  // card I3D: Image to 3D... after Form Language...
    // Card 58E: Pattern & Cloth and the four vehicle items are not in the shown Tools menu; the layout file keeps them.
    for (const char* gone : {"menu:menu.tools_pattern_cloth", "tools.vehicle", "tools.vehicle_part", "tools.vehicle_style", "tools.vehicle_design"})
        CHECK(!tools.contains(QString::fromLatin1(gone)));
    CHECK(!reg.menu(QStringLiteral("menu.tools_pattern_cloth")));
    const QStringList toolsFull = itemsOf(reg, QStringLiteral("menu.tools"), true);
    const int lmFull = toolsFull.indexOf(QStringLiteral("menu:menu.tools_live_modeling"));
    CHECK(lmFull > 0 && toolsFull.mid(lmFull + 3, 5) == (QStringList{QStringLiteral("menu:menu.tools_pattern_cloth"), QStringLiteral("tools.vehicle"),
                                                                   QStringLiteral("tools.vehicle_part"), QStringLiteral("tools.vehicle_style"),
                                                                   QStringLiteral("tools.vehicle_design")}));
    // Nowhere in the shown interface: no menu item, no button, no WhereIs place.
    for (const char* n : {"Vehicle", "VehiclePart", "VehicleStyle", "VehicleDesign", "Pattern", "Seam", "ClothSim", "Mannequin", "Fabric", "PatternView"}) {
        const Command* c = reg.commandByName(QString::fromLatin1(n));
        CHECK(c && reg.isHiddenInUi(c->id) && wherePlaces(reg, c->id).isEmpty());
    }
    CHECK(!reg.isHiddenInUi(QStringLiteral("tools.form_style")) && !reg.isHiddenInUi(QStringLiteral("tools.image_to_3d")));
    CHECK(tools.contains(QStringLiteral("tools.make_node_tool")) && tools.contains(QStringLiteral("tools.node_ui")));  // kept
    QStringList liveItems = itemsOf(reg, QStringLiteral("menu.tools_live_modeling"));
    liveItems.removeAll(QStringLiteral("-"));
    CHECK(liveItems.size() == 16);  // card BASE: Conform to Guide, Form Handle, Fit Base to Reference; card CAGE: Section Cage; card CODEGEN: Run Generator; card GENSLIDER: Generator Sliders
    CHECK(liveItems.indexOf(QStringLiteral("tools.generator_sliders")) == liveItems.indexOf(QStringLiteral("tools.run_generator")) + 1);
    QStringList clothItems = itemsOf(reg, QStringLiteral("menu.tools_pattern_cloth"), true);
    clothItems.removeAll(QStringLiteral("-"));
    CHECK(clothItems.size() == 11);  // card 63B: Cloth Simulation after Arrange Pieces; card 63C: three after it; card 68A: two more
    CHECK(clothItems.mid(clothItems.indexOf(QStringLiteral("tools.cloth_sim")), 4) ==
          (QStringList{QStringLiteral("tools.cloth_sim"), QStringLiteral("tools.cloth_bake"), QStringLiteral("tools.cloth_stretch_map"),
                       QStringLiteral("tools.patterns_out")}));
    const QList<QPair<QString, QString>> runs = {
        {QStringLiteral("file.export_gltf"), QStringLiteral("ExportGltf")},   {QStringLiteral("file.export_usd"), QStringLiteral("ExportUsd")},
        {QStringLiteral("file.live_export"), QStringLiteral("LiveExport")},   {QStringLiteral("edit.save_as_asset"), QStringLiteral("SaveAsAsset")},
        {QStringLiteral("tools.form_style"), QStringLiteral("FormStyle")},    {QStringLiteral("tools.add_modifier"), QStringLiteral("AddModifier")},
        {QStringLiteral("tools.bake_cloner"), QStringLiteral("BakeCloner")},  {QStringLiteral("tools.pattern"), QStringLiteral("Pattern")},
        {QStringLiteral("view.pattern_view"), QStringLiteral("PatternView")}, {QStringLiteral("tools.sel_references"), QStringLiteral("SelReferences")},
        {QStringLiteral("file.read_music"), QStringLiteral("ReadMusic")},
        {QStringLiteral("tools.cloth_sim"), QStringLiteral("ClothSim")},  // card 63B
        {QStringLiteral("tools.cloth_bake"), QStringLiteral("ClothBake")},  // card 63C
        {QStringLiteral("tools.cloth_stretch_map"), QStringLiteral("ClothStretchMap")},
        {QStringLiteral("tools.patterns_out"), QStringLiteral("PatternsOut")},
        {QStringLiteral("tools.image_to_3d"), QStringLiteral("ImageTo3D")},  // card I3D
        {QStringLiteral("render.render_window"), QStringLiteral("RenderWindow")},  // card THREE-RENDER
        {QStringLiteral("render.presentation_board"), QStringLiteral("PresentationBoard")},  // card SHOW-BOARD
    };
    for (const auto& [action, name] : runs) {
        const Command* c = reg.commandForAction(action);
        CHECK(c && c->name == name);
    }
    for (const QString& a : liveItems + clothItems) CHECK(reg.commandForAction(a) != nullptr);
    // Commands kept for recording and AI only: no menu item, no button.
    for (const char* n : {"SetObjectName", "SetObjectColor", "NodeSet"}) {
        const Command* c = reg.commandByName(QString::fromLatin1(n));
        CHECK(c && wherePlaces(reg, c->id).isEmpty());
    }

    // Card 58E: Tracery*, Arch, Volute and Moulding in Curve > Tracery and Arches (after Generative) and on a Tracery tab
    // after Scale Tools; ArchStyle and ArchStyleSheet in Sketch > Architecture Objects after Style Moves....
    {
        const QStringList curve = itemsOf(reg, QStringLiteral("menu.curve"));
        CHECK(curve.indexOf(QStringLiteral("menu:menu.curve_tracery")) == curve.indexOf(QStringLiteral("menu:menu.curve_generative")) + 1);
        QStringList tr = itemsOf(reg, QStringLiteral("menu.curve_tracery"));
        tr.removeAll(QStringLiteral("-"));
        // 2026-12-24: TraceryPanel first in the menu and on the tab (docs/commands/tracery.md section 19).
        CHECK(tr == (QStringList{QStringLiteral("curve.tracery_panel"), QStringLiteral("curve.tracery"), QStringLiteral("curve.tracery_graph"), QStringLiteral("curve.tracery_drawing"),
                                 QStringLiteral("curve.tracery_field"), QStringLiteral("curve.tracery_cut"), QStringLiteral("curve.tracery_map"),
                                 QStringLiteral("curve.tracery_solid"), QStringLiteral("curve.tracery_check"), QStringLiteral("curve.arch"),
                                 QStringLiteral("curve.volute"), QStringLiteral("curve.moulding")}));
        CHECK(tabs.indexOf(QStringLiteral("tb.tracery")) == tabs.indexOf(QStringLiteral("tb.scale_tools")) + 1);
        const Toolbar* tt = reg.toolbar(QStringLiteral("tb.tracery"));
        CHECK(tt && tt->label == u"Tracery" && tt->buttons.size() == 9);
        QStringList every;
        if (tt)
            for (const auto& b : tt->buttons) {
                every << b.left;
                if (!b.right.isEmpty()) every << b.right;
            }
        for (const QString& a : tr) CHECK(every.contains(a));  // every command on a button (left or right click)
        const QStringList ao = itemsOf(reg, QStringLiteral("menu.arch_objects"));
        const int sm = ao.indexOf(QStringLiteral("tools.arch_move"));
        CHECK(sm > 0 && ao.mid(sm + 1, 2) == (QStringList{QStringLiteral("tools.arch_style"), QStringLiteral("tools.arch_style_sheet")}));
        for (const char* n : {"Tracery", "TraceryGraph", "TraceryField", "TraceryCut", "TraceryMap", "TracerySolid", "TraceryCheck", "TraceryDrawing",
                              "Arch", "Volute", "Moulding", "ArchStyle", "ArchStyleSheet"}) {
            const Command* c = reg.commandByName(QString::fromLatin1(n));
            CHECK(c && !wherePlaces(reg, c->id).isEmpty() && reg.commandMenuPath(c->id).size() >= 2);
        }
    }

    // 3: WhereIs finds the new places.
    const Command* am = reg.commandByName(QStringLiteral("AddModifier"));
    const auto amPlaces = am ? wherePlaces(reg, am->id) : QVector<WherePlace>{};
    CHECK(hasPlace(amPlaces, QStringLiteral("Menu: Tools > Live Modeling > Add Modifier")));
    CHECK(hasPlace(amPlaces, QStringLiteral("Toolbar: Live tab > AddModifier (left click)")));
    const Command* cm = reg.commandByName(QStringLiteral("CollapseModifiers"));
    CHECK(cm && hasPlace(wherePlaces(reg, cm->id), QStringLiteral("Toolbar: Live tab > EditModifiers (right click)")));
    const Command* seam = reg.commandByName(QStringLiteral("Seam"));
    // The Cloth tab is off the tab bar (user 2026-12-10) and clothing dropped (card 58E, 2026-12-11): WhereIs names no place.
    CHECK(seam && wherePlaces(reg, seam->id).isEmpty());
    const Command* gl = reg.commandByName(QStringLiteral("ExportGltf"));
    CHECK(gl && hasPlace(wherePlaces(reg, gl->id), QStringLiteral("Menu: File > Export glTF...")));
    const Command* rm = reg.commandByName(QStringLiteral("ReadMusic"));
    CHECK(rm && hasPlace(wherePlaces(reg, rm->id), QStringLiteral("Menu: File > Read Music...")));
    // Knife card (docs/commands/knife.md): one button on the SubD Tools and Mesh Tools tabs (left Knife, right
    // KnifeProject); SubD > Knife, Knife Project after Insert Point; Mesh > the same after Bevel.
    for (const char* tab : {"tb.sub_d_tools", "tb.mesh_tools"}) {
        const Toolbar* t = reg.toolbar(QString::fromLatin1(tab));
        int found = 0;
        if (t)
            for (const auto& b : t->buttons)
                if (b.left == u"subd.knife") found += b.right == u"subd.knife_project" ? 1 : 100;
        CHECK(found == 1);
    }
    for (const auto& [menu, before] : {std::pair{"menu.sub_d", "subd.insert_point"}, std::pair{"menu.mesh", "subd.bevel"}}) {
        const QStringList items = itemsOf(reg, QString::fromLatin1(menu));
        const int at = items.indexOf(QString::fromLatin1(before));
        CHECK(at >= 0 && items.mid(at + 1, 2) == (QStringList{QStringLiteral("subd.knife"), QStringLiteral("subd.knife_project")}));
    }
    const Command* kc = reg.commandForAction(QStringLiteral("subd.knife"));
    const Command* kp = reg.commandForAction(QStringLiteral("subd.knife_project"));
    CHECK(kc && kc->name == u"Knife" && kp && kp->name == u"KnifeProject");
    if (kc) {
        const auto kn = wherePlaces(reg, kc->id);
        CHECK(hasPlace(kn, QStringLiteral("Menu: SubD > Knife")) && hasPlace(kn, QStringLiteral("Menu: Mesh > Knife")));
        if (std::getenv("DNURBS_UI_PLACEMENT_VERBOSE"))
            for (const auto& p : kn) std::printf("    %s\n", qPrintable(p.text));
    }
    if (std::getenv("DNURBS_UI_PLACEMENT_VERBOSE"))
        for (const auto& p : amPlaces) std::printf("    %s\n", qPrintable(p.text));

    // 4: every new icon: the file, compiled in, valid, its own drawing (not the placeholder), ink and red in it.
    for (const QString& id : kIcons) {
        CHECK(QFile::exists(QStringLiteral(DNURBS_SOURCE_DIR "/assets/icons/%1.svg").arg(id)));
        CHECK(PlaceholderIcon::hasArtwork(id));
        QSvgRenderer svg(QStringLiteral(DNURBS_SOURCE_DIR "/assets/icons/%1.svg").arg(id));
        CHECK(svg.isValid() && svg.viewBox() == QRect(0, 0, 24, 24));
        const QImage img = render(id, 48);
        int ink = 0, red = 0, opaque = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = QColor::fromRgba(img.pixel(x, y));
                if (c.alpha() < 200) continue;
                ++opaque;
                if (c.red() < 60 && c.green() < 60 && c.blue() < 60) ++ink;
                if (c.red() > 190 && c.green() < 120 && c.blue() < 100) ++red;
            }
        const bool drawn = opaque > 300 && ink > 40 && red > 8;
        if (!drawn) std::printf("    %s: opaque %d, ink %d, red %d\n", qPrintable(id), opaque, ink, red);
        CHECK(drawn);
        // What a button shows is this drawing, not the initials placeholder.
        const QImage shown = PlaceholderIcon::forCommand(id, id, true).pixmap(48, 48).toImage();
        const QImage placeholder = PlaceholderIcon::make(id, false).pixmap(48, 48).toImage();
        CHECK(!shown.isNull() && shown != placeholder);
    }
    // No two of them the same picture.
    for (int i = 0; i < kIcons.size(); ++i)
        for (int j = i + 1; j < kIcons.size(); ++j) CHECK(render(kIcons[i], 24) != render(kIcons[j], 24));
    if (const char* path = std::getenv("DNURBS_ICON_SHEET"); path && *path) sheet(path);
}

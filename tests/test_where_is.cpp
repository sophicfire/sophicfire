// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// WhereIs (docs/commands/where_is.md, section 5): the places found for commands in the real layout.
#include <QCoreApplication>
#include <QFile>
#include <cstdio>

#include "Registry.h"
#include "WhereIs.h"

namespace {
int failed = 0, checks = 0;
void check(bool ok, const char* what, int line)
{
    ++checks;
    if (!ok) {
        ++failed;
        std::printf("  FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

QVector<WherePlace> of(const Registry& reg, const char* name)
{
    const Command* c = reg.commandByName(QString::fromLatin1(name));
    return c ? wherePlaces(reg, c->id) : QVector<WherePlace>{};
}
bool any(const QVector<WherePlace>& ps, const QString& text)
{
    for (const auto& p : ps)
        if (p.text == text) return true;
    return false;
}
void dump(const QVector<WherePlace>& ps)
{
    for (const auto& p : ps) std::printf("    %s\n", qPrintable(p.text));
}
}  // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    Registry reg;
    QString error;
    if (!reg.load(QStringLiteral(DNURBS_SOURCE_DIR "/registry"), &error)) {
        std::printf("cannot load the registry: %s\n", qPrintable(error));
        return 1;
    }
    // 1: AreaCentroid: the menu, and buttons in the left toolbar's flyouts, the one needing fewest first.
    const auto ac = of(reg, "AreaCentroid");
    CHECK(!ac.isEmpty() && ac.front().kind == WherePlace::Kind::Menu);
    CHECK(any(ac, QStringLiteral("Menu: Analyze > Mass Properties > Area Centroid")));
    CHECK(any(ac, QStringLiteral("Toolbar: Left toolbar > Dir ▸ Analyze > AreaCentroid (left click)")));
    CHECK(any(ac, QStringLiteral("Toolbar: Left toolbar > Dir ▸ Analyze > AreaCentroid ▸ Mass Properties > AreaCentroid (left click)")));
    int lastDepth = 0;
    bool ordered = true;
    for (const auto& p : ac)
        if (p.kind == WherePlace::Kind::Button) {
            if (p.steps.size() < lastDepth) ordered = false;
            lastDepth = p.steps.size();
        }
    CHECK(ordered);
    // The way to a button inside two flyouts: three buttons, the first on the left toolbar.
    for (const auto& p : ac)
        if (p.text.endsWith(QStringLiteral("Mass Properties > AreaCentroid (left click)"))) {
            CHECK(p.root == WherePlace::Root::Side && p.steps.size() == 3);
            const Toolbar* last = reg.toolbar(p.steps.back().first);
            CHECK(last && last->buttons[p.steps.back().second].left == u"analyze.area_centroid");
        }
    // 2: What: the right click of List.
    const auto what = of(reg, "What");
    CHECK(any(what, QStringLiteral("Toolbar: Left toolbar > Check ▸ Diagnostics > List (right click)")));
    for (const auto& p : what)
        if (p.kind == WherePlace::Kind::Button) CHECK(p.right);
    // Domain, EvaluateUVPt: the right clicks of Length and of PointsFromUV; EvaluateUVPt in a submenu too.
    CHECK(any(of(reg, "Domain"), QStringLiteral("Toolbar: Left toolbar > Dir ▸ Analyze > Length (right click)")));
    const auto uv = of(reg, "EvaluateUVPt");
    bool menu = false, rightOfPointsFromUV = false;
    for (const auto& p : uv) {
        menu |= p.kind == WherePlace::Kind::Menu && p.menus.size() == 2;
        rightOfPointsFromUV |= p.right && p.text.endsWith(QStringLiteral("PointsFromUV (right click)"));
    }
    CHECK(menu && rightOfPointsFromUV);
    // A command on a top tab: Line is on the left toolbar first.
    const auto line = of(reg, "Line");
    CHECK(!line.isEmpty());
    // 6: a command typed only (a made-up id): nowhere.
    CHECK(wherePlaces(reg, QStringLiteral("no.such_command")).isEmpty());
    // The short form for the list.
    CHECK(ac.front().brief == QStringLiteral("Analyze ▸ Mass Properties"));
    {
        // docs/commands/sketch_menu_mode.md 1: a top menu "Sketch" right after Solid, grouped as the card has it, and a
        // "Sketch" toolbar tab right after Solid Tools with the same commands.
        const QStringList& bar = reg.layout().menubar;
        CHECK(bar.indexOf(QStringLiteral("menu.sketch")) == bar.indexOf(QStringLiteral("menu.solid")) + 1);
        const Menu* sk = reg.menu(QStringLiteral("menu.sketch"));
        CHECK(sk && sk->label == u"Sketch");
        QStringList groups, current;
        for (const MenuItem& it : sk ? sk->items : QVector<MenuItem>{}) {
            if (it.kind == MenuItem::Separator) {
                groups << current.join(QStringLiteral(","));
                current.clear();
            } else if (it.kind == MenuItem::Submenu) {
                current << QStringLiteral(">") + it.label;
            } else {
                const Command* c = reg.commandForAction(it.target);
                current << (c ? c->name : QStringLiteral("?"));
            }
        }
        groups << current.join(QStringLiteral(","));
        CHECK(groups.size() == 8);
        CHECK(groups.value(0) == u"SketchLine,SketchRectangle,SketchCircle,SketchPolygon,SketchArc");
        CHECK(groups.value(1) == u"SketchPushPull,SketchMove,SketchRotate,SketchOffset,SketchFollowMe,SketchEraser,SketchCut,SketchHole");
        CHECK(groups.value(2) == u"SketchMakeGroup,SketchMakeComponent,SketchExplode,SketchEditGroup,SketchPaint");
        CHECK(groups.value(3) == u"SketchToPolysurface,SketchFromPolysurface,ToSubD");  // and to SubD (the user, 2026-11-16)
        CHECK(groups.value(4) == u"Sketchdisplaymode,SketchProjection,Shadows,ShadowSettings");  // shadows.md: the sun's two after the views
        CHECK(groups.value(5) == u"SketchMode");
        // docs/commands/sketch_1001_*.md: the architectural tools in submenus after them, one flyout button per group.
        CHECK(groups.value(6) == u">Setting Out,>Draw,>Edit,>Arrays,>Walls,>Stairs,>Windows & Doors,>Roofs");
        CHECK(groups.value(7) == u">Architecture Objects");  // card 35A: docs/commands/arch_objects_semantics.md
        const Menu* stairs = reg.menu(QStringLiteral("menu.sketch_1001_stairs"));
        CHECK(stairs && stairs->items.size() == 4);
        CHECK(any(of(reg, "SketchSpiralStair"), QStringLiteral("Menu: Sketch > Stairs > Spiral Stair")));
        const Toolbar* roofs = reg.toolbar(QStringLiteral("tb.sketch_1001_roofs"));
        // Card 75E: SketchRoof (any plan, seven types) first, then the framing, SketchHipRoof kept (= SketchRoof Type=Hip).
        CHECK(roofs && roofs->buttons.size() == 4);
        if (roofs && roofs->buttons.size() == 4) {
            CHECK(roofs->buttons[0].left == u"sketch.sketch_roof");
            CHECK(roofs->buttons[3].left == u"sketch.sketch_hip_roof");
        }
        // Commands of the edit-tools card not merged yet: there under their ids, planned (grey) until they are.
        const Command* offset = reg.commandByName(QStringLiteral("SketchOffset"));
        CHECK(offset && offset->id == u"sketch.sketch_offset");
        const QStringList& tabs = reg.layout().toolbarTabs;
        CHECK(tabs.indexOf(QStringLiteral("tb.sketch")) == tabs.indexOf(QStringLiteral("tb.solid_tools")) + 1);
        const Toolbar* tb = reg.toolbar(QStringLiteral("tb.sketch"));
        CHECK(tb && tb->label == u"Sketch" && tb->buttons.size() == 25 + 8);  // + ToSubD and Shadows (right: ShadowSettings)
        CHECK(any(of(reg, "SketchCircle"), QStringLiteral("Menu: Sketch > Circle")));
    }
    {
        // docs/commands/sculpt.md, 修正 2026-11-17: the Sculpt tab holds the remesh and retopology tools after a gap.
        const Toolbar* tb = reg.toolbar(QStringLiteral("tb.sculpt"));
        CHECK(tb && tb->buttons.size() == 5 + 6);
        if (tb && tb->buttons.size() == 11) {
            const char* tools[] = {"mesh.voxel_remesh", "subd.quad_remesh", "subd.retopo_draw", "subd.project_to_target",
                                   "subd.polygroups", "subd.groups_to_creases"};
            for (int k = 0; k < 6; ++k) {
                const ToolButtonDef& b = tb->buttons[5 + k];
                CHECK(b.left == QLatin1String(tools[k]));
                CHECK(b.separatorBefore == (k == 0));  // one gap, before VoxelRemesh
                CHECK(QFile::exists(QStringLiteral(DNURBS_SOURCE_DIR "/assets/icons/%1.svg").arg(b.left)));
                CHECK(reg.commandForAction(b.left) != nullptr);
            }
            for (int k = 0; k < 5; ++k) CHECK(!tb->buttons[k].separatorBefore);
        }
    }
    if (failed) {
        dump(ac);
        dump(what);
    }
    std::printf("%s where_is (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}

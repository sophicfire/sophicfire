// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 42B (docs/commands/diagram.md, section 13): the other kinds of diagram (exploded axon, programme stack, section
// perspective), the style file's checks and the user's own styles.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/Diagram.h"
#include "core/Document.h"
#include "testing.h"

namespace {

bool hasProblem(const std::vector<std::string>& problems, const std::string& part)
{
    return std::any_of(problems.begin(), problems.end(), [&](const std::string& p) { return p.find(part) != std::string::npos; });
}

int countRole(const dn::DiagramTile& t, const std::string& role)
{
    return int(std::count_if(t.items.begin(), t.items.end(), [&](const dn::DiagramItem& i) { return i.role == role; }));
}

bool hasText(const dn::DiagramTile& t, const std::string& text)
{
    return std::any_of(t.items.begin(), t.items.end(), [&](const dn::DiagramItem& i) { return i.kind == dn::DiagramItem::Kind::Text && i.text == text; });
}

std::filesystem::path scratchFolder(const std::string& name)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto p = std::filesystem::temp_directory_path() / ("dnurbs_test_" + name + "_" + std::to_string(stamp));
    std::filesystem::create_directories(p);
    return p;
}

}  // namespace

TEST(diagram_42b_style_checks)
{
    // The built-in style passes; each kind of mistake is named by its key.
    const dn::DiagramStyle& lineage = dn::diagramStyle();
    CHECK(!lineage.sourceText.empty());
    CHECK(dn::validateDiagramStyle(lineage.sourceText).empty());
    CHECK(std::abs(lineage.stackTableWidth - 250) < 1e-9 && lineage.sectionBands == 6);
    auto p = dn::validateDiagramStyle(R"({"id": "x", "tile": {"widht": 300}})");
    CHECK(hasProblem(p, "tile.widht: no such key (did you mean width?)"));
    p = dn::validateDiagramStyle(R"({"id": "x", "colors": {"op": "#E8472"}})");
    CHECK(hasProblem(p, "colors.op: \"#E8472\" is not a colour"));
    p = dn::validateDiagramStyle(R"({"id": "x", "lines": {"outline": {"color": "inky", "width": -1, "dash": [3]}}})");
    CHECK(hasProblem(p, "lines.outline.color: \"inky\""));
    CHECK(hasProblem(p, "lines.outline.width: -1 is out of range"));
    CHECK(hasProblem(p, "lines.outline.dash"));
    p = dn::validateDiagramStyle(R"({"id": "x", "hidden_edges": {"draw": "some"}, "figures": {"hidden": true}, "_note": "notes are fine"})");
    CHECK(hasProblem(p, "hidden_edges.draw: \"some\" is not one of back, all, none"));
    CHECK(hasProblem(p, "figures.hidden"));
    CHECK(p.size() == 2);
    CHECK(hasProblem(dn::validateDiagramStyle(R"({"name": "no id"})"), "id: a style needs an id"));
    CHECK(hasProblem(dn::validateDiagramStyle("{ not json"), "not JSON"));
    // parseDiagramStyle refuses with the first problem named.
    std::string why;
    CHECK(!dn::parseDiagramStyle(R"({"id": "x", "tile": {"widht": 300}, "sun": {"rays": "8"}})", &why));
    CHECK(why.find("tile.widht") != std::string::npos || why.find("sun.rays") != std::string::npos);
    CHECK(why.find("1 more") != std::string::npos);
}

TEST(diagram_42b_user_styles)
{
    const auto folder = scratchFolder("styles");
    // Duplicate: the built-in style's whole text under a new id and name.
    std::string why;
    const std::string path = dn::duplicateDiagramStyle(dn::diagramStyle(), folder.string(), "My Grey", &why);
    CHECK(!path.empty());
    CHECK(std::filesystem::exists(path));
    CHECK(std::filesystem::path(path).filename() == "my_grey.json");
    // A second style made by hand with one colour changed, one with a mistake, one with a built-in id.
    {
        std::ofstream(folder / "blue.json") << R"({"id": "blue", "name": "Blue", "colors": {"op": "#2050e0"}})";
        std::ofstream(folder / "broken.json") << R"({"id": "broken", "colors": {"op": "#2050e0"}, "tile": {"colums": 2}})";
        std::ofstream(folder / "lineage.json") << R"({"id": "lineage", "name": "Mine"})";
        std::ofstream(folder / "based.json") << R"({"id": "based", "based_on": "nothing"})";
    }
    const dn::DiagramUserStyles u = dn::loadUserDiagramStyles(folder.string());
    CHECK(u.styles.size() == 3);  // blue, lineage-user, my_grey
    CHECK(u.problems.size() == 2);
    if (u.problems.size() == 2) {
        CHECK(u.problems[0].first == "based.json" && u.problems[0].second.find("based_on") != std::string::npos);
        CHECK(u.problems[1].first == "broken.json");
        CHECK(u.problems[1].second.find("tile.colums") != std::string::npos && u.problems[1].second.find("columns") != std::string::npos);
    }
    const dn::DiagramStyle* blue = dn::findDiagramStyle("blue");
    CHECK(blue && blue->color("op").hex() == "#2050e0" && !blue->file.empty());
    // Only what it changes: the rest from the style it is based on (the built-in one).
    CHECK(blue && blue->color("side_light") == dn::diagramStyle().color("side_light") && std::abs(blue->line("outline").width - 1.5) < 1e-9);
    CHECK(blue && blue->programs.size() == dn::diagramStyle().programs.size());
    const dn::DiagramStyle* mine = dn::findDiagramStyle("my_grey");
    CHECK(mine && mine->name == "My Grey" && mine->color("op") == dn::diagramStyle().color("op"));
    CHECK(dn::findDiagramStyle("lineage-user") != nullptr);
    CHECK(&dn::diagramStyle("lineage") == &dn::builtInDiagramStyles().front());  // the built-in one still wins its id
    CHECK(dn::allDiagramStyles().size() == dn::builtInDiagramStyles().size() + 3);
    // Read again unchanged: the same style in memory (a sheet drawn with it stays good).
    const dn::DiagramStyle* before = dn::findDiagramStyle("blue");
    dn::loadUserDiagramStyles(folder.string());
    CHECK(dn::findDiagramStyle("blue") == before);
    // Edited: the new colour (the old one is still in memory).
    std::ofstream(folder / "blue.json") << R"({"id": "blue", "name": "Blue", "colors": {"op": "#10a040"}})";
    dn::loadUserDiagramStyles(folder.string());
    CHECK(dn::findDiagramStyle("blue")->color("op").hex() == "#10a040");
    CHECK(before->color("op").hex() == "#2050e0");
    // A duplicate of a duplicate gets its own id.
    const std::string again = dn::duplicateDiagramStyle(*mine, folder.string(), "My Grey", &why);
    CHECK(std::filesystem::path(again).filename() == "my_grey_2.json");
    // Drawing with a user style.
    dn::DiagramRequest rq;
    rq.steps = {dn::diagramSixStepExample()[1]};
    rq.style = dn::findDiagramStyle("blue");
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    bool green = false;
    for (const auto& it : sh.tiles[0].items) green = green || (it.fill && it.fillColor.hex() == "#10a040");
    CHECK(green);
    dn::loadUserDiagramStyles({});  // nothing of the test's left for the other tests
    CHECK(dn::findDiagramStyle("blue") == nullptr);
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
}

TEST(diagram_42b_kind_names)
{
    CHECK(dn::diagramKindFromName("program_stack") == dn::DiagramKind::ProgramStack);
    CHECK(dn::diagramKindFromName("ProgramStack") == dn::DiagramKind::ProgramStack);
    CHECK(dn::diagramKindFromName("Exploded") == dn::DiagramKind::Exploded);
    CHECK(dn::diagramKindFromName("section-perspective") == dn::DiagramKind::SectionPerspective);
    CHECK(!dn::diagramKindFromName("nonsense"));
    CHECK(dn::diagramKindName(dn::DiagramKind::SectionPerspective) == "section_perspective");
}

TEST(diagram_42b_exploded)
{
    // The six-step model's last step by floor: shops and the public wing below, housing above, apart; dashes between.
    dn::DiagramRequest rq;
    rq.steps = {dn::diagramSixStepExample()[5]};
    const dn::DiagramSheet flat = dn::buildDiagram(rq);
    rq.kind = dn::DiagramKind::Exploded;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.kind == dn::DiagramKind::Exploded);
    CHECK(sh.partNames == std::vector<std::string>({"1F", "2F"}));
    CHECK(countRole(sh.tiles[0], "align") >= 3);  // four corners, the one behind hidden
    CHECK(hasText(sh.tiles[0], "1F") && hasText(sh.tiles[0], "2F"));
    CHECK(countRole(sh.tiles[0], "previous") == 0);  // the step's ghost is not part of an exploded drawing
    CHECK(countRole(flat.tiles[0], "previous") > 0);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  exploded six: %s\n", p.c_str());
    CHECK(c.ok());
    // The names stand left of the drawing, right-aligned in one column.
    double right = -1e300, left = 1e300;
    for (const auto& it : sh.tiles[0].items) {
        if (it.kind == dn::DiagramItem::Kind::Text && (it.text == "1F" || it.text == "2F")) {
            CHECK(!it.anchorEnd);
            right = std::max(right, it.center.x);
        }
        if (it.layer == "fill") left = std::min(left, it.box().m_min.x);
    }
    CHECK(right < left);
    // The building by floor: six floors and the roof, a gap the style's (one floor) under each.
    rq.steps = {dn::diagramTowerExample("structure")};
    const dn::DiagramSheet tower = dn::buildDiagram(rq);
    CHECK(tower.partNames == std::vector<std::string>({"1F", "2F", "3F", "4F", "5F", "6F", "RF"}));
    CHECK(dn::checkDiagram(tower, &rq).ok());
    // By layer and by part.
    rq.explodeBy = "layer";
    const dn::DiagramSheet byLayer = dn::buildDiagram(rq);
    CHECK(std::find(byLayer.partNames.begin(), byLayer.partNames.end(), "Slabs") != byLayer.partNames.end());
    CHECK(std::find(byLayer.partNames.begin(), byLayer.partNames.end(), "Walls") != byLayer.partNames.end());
    rq.steps = {dn::diagramSixStepExample()[5]};
    rq.explodeBy = "part";
    CHECK(dn::buildDiagram(rq).partNames.size() == 4);  // housing, the public wing, shops, the courtyard's planting
    // No gap: the parts stay where they are (no dashes).
    rq.explodeBy = "floor";
    rq.explodeGap = 0;
    CHECK(countRole(dn::buildDiagram(rq).tiles[0], "align") == 0);
}

TEST(diagram_42b_program_stack)
{
    // Programmes from the layers' names; floor areas in m2 (a 4.5 m ground floor counts once).
    const dn::DiagramStep spaces = dn::diagramTowerExample("spaces");
    const auto& st = dn::diagramStyle();
    dn::DiagramObject o;
    o.layer = "L2 办公";
    CHECK(dn::diagramProgramOf(o, st) == "off");
    o.layer = "Building::Housing";
    CHECK(dn::diagramProgramOf(o, st) == "res");
    o.layer = "res";
    CHECK(dn::diagramProgramOf(o, st) == "res");
    o.layer = "Slabs";
    CHECK(dn::diagramProgramOf(o, st).empty());
    o.role = "program:com";
    CHECK(dn::diagramProgramOf(o, st) == "com");
    const auto areas = dn::diagramProgramAreas(spaces, st, 1);
    std::map<std::string, std::pair<double, int>> by;
    for (const auto& a : areas) by[a.key] = {a.area, a.floors};
    CHECK(areas.size() == 5);
    CHECK(!areas.empty() && areas.front().key == "res");  // the style's order
    CHECK(std::abs(by["com"].first - 204) < 0.5 && by["com"].second == 1);
    CHECK(std::abs(by["off"].first - 728) < 0.5 && by["off"].second == 2);
    CHECK(std::abs(by["pub"].first - 524) < 0.5 && by["pub"].second == 2);
    CHECK(std::abs(by["res"].first - 536) < 0.5 && by["res"].second == 2);
    CHECK(std::abs(by["trn"].first - 120) < 0.5 && by["trn"].second == 6);
    // In millimetres: the same square metres.
    {
        dn::DiagramStep mm = spaces;
        for (auto& ob : mm.objects) {
            std::shared_ptr<ON_Geometry> g(ob.geometry->Duplicate());
            g->Transform(ON_Xform::DiagonalTransformation(1000));
            ob.geometry = g;
        }
        double res = 0;
        for (const auto& a : dn::diagramProgramAreas(mm, st, 0.001))
            if (a.key == "res") res = a.area;
        CHECK(std::abs(res - 536) < 0.5);
    }
    dn::DiagramRequest rq;
    rq.steps = {spaces};
    rq.kind = dn::DiagramKind::ProgramStack;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(std::abs(sh.width - (st.tileWidth + st.stackTableWidth)) < 1e-9);
    CHECK(sh.programAreas.size() == 5);
    CHECK(sh.partNames.size() == 6);
    CHECK(hasText(sh.tiles[0], "住宅") && hasText(sh.tiles[0], "536") && hasText(sh.tiles[0], "2,112"));  // the total
    CHECK(countRole(sh.tiles[0], "program:res") >= 3);  // blocks, the swatch and the bar
    // The table on the right, the drawing on the left.
    double drawingRight = -1e300, tableLeft = 1e300;
    for (const auto& it : sh.tiles[0].items) {
        const ON_BoundingBox b = it.box();
        if (!b.IsValid() || it.layer == "text") continue;
        if (it.layer == "legend") tableLeft = std::min(tableLeft, b.m_min.x);
        else drawingRight = std::max(drawingRight, b.m_max.x);
    }
    CHECK(drawingRight < tableLeft);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  stack: %s\n", p.c_str());
    CHECK(c.ok());
}

TEST(diagram_42b_section_perspective)
{
    dn::DiagramRequest rq;
    rq.steps = {dn::diagramTowerExample("structure")};
    rq.kind = dn::DiagramKind::SectionPerspective;
    rq.view.kind = dn::DiagramViewKind::Section;
    rq.view.section = ON_Plane(ON_3dPoint(12, 8.6, 0), -ON_3dVector::YAxis);
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 1);
    const auto& st = dn::diagramStyle();
    CHECK(std::abs(sh.width - st.tileWidth * st.sectionTileWidth) < 1e-9);
    const auto& t = sh.tiles[0];
    // The cut filled with the ink; the lines in several depth bands, the far ones paler and thinner.
    int cuts = 0;
    std::set<std::string> colours;
    double nearW = 0, farW = 1e9;
    int nearGrey = 0, farGrey = 255;
    for (const auto& it : t.items) {
        if (it.layer == "section" && it.kind == dn::DiagramItem::Kind::Polygon && it.fillColor == st.color("ink")) ++cuts;
        if (it.role == "depth") {
            colours.insert(it.strokeColor.hex());
            if (it.layer == "line") nearW = std::max(nearW, it.width), nearGrey = std::max(nearGrey, int(it.strokeColor.r));
            else farW = std::min(farW, it.width), farGrey = std::min(farGrey, int(it.strokeColor.r));
        }
    }
    CHECK(cuts >= 8);  // slabs, walls, partitions
    CHECK(colours.size() >= 3);
    CHECK(nearW > farW);
    CHECK(farGrey > nearGrey);  // further: lighter
    // People and trees behind the cut drawn; the ones in front of it (none here) not.
    CHECK(countRole(t, "person") > 0);
    CHECK(countRole(t, "tree") > 0);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  section: %s\n", p.c_str());
    CHECK(c.ok());
    // A cut through the middle of the six-step model (no plane given): it draws, the checks pass.
    rq.steps = {dn::diagramSixStepExample()[5]};
    rq.view = dn::DiagramView{};
    const dn::DiagramSheet six = dn::buildDiagram(rq);
    int sixCuts = 0;
    for (const auto& it : six.tiles[0].items) sixCuts += it.layer == "section" && it.kind == dn::DiagramItem::Kind::Polygon;
    CHECK(sixCuts >= 2);
    CHECK(dn::checkDiagram(six, &rq).ok());
    // The SVG keeps the bands as groups.
    const std::string svg = dn::diagramSvg(sh);
    CHECK(svg.find("class=\"depth\"") != std::string::npos && svg.find("class=\"section\"") != std::string::npos);
}

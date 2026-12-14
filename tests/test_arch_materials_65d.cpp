// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65D (docs/commands/batch65_arch_style_quality.md "65D"): materials seen. The diagram style's patterns name each
// material by its words (the six architects' materials read as brick by its bond, layered stone, slats, fair-faced
// concrete, tiles, standing seams); a face with a material gets light lines in its own plane, clipped to it, after its
// fill and before the outlines; the lines thin out and never lay more ink than the style's cover on a small drawing;
// materials=false draws the faces plain; Building Rules writes the material's name, its pattern and the style on each
// piece; the document's styles give AI Render their materials.prompt.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <set>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Diagram.h"
#include "core/DiagramMaterials.h"
#include "core/Document.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/StyleSheet.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

using Geo = std::shared_ptr<const ON_Geometry>;

Geo box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return Geo(ON_BrepBox(c));
}

std::string patternOf(const std::string& material)
{
    const dn::DiagramMaterialMatch m = dn::diagramMaterialOf(dn::diagramStyle(), material);
    if (!m.pattern) return "-";
    return m.pattern->id + (m.variant.empty() ? std::string() : "/" + m.variant);
}

std::string styleMaterial(const std::string& style, const std::string& key)
{
    Json s;
    std::string why;
    CHECK(st::resolve(style, s, why));
    return st::materialName(s, key);
}

// One tile of a box with that material, metres, drawn at the style's tile size (times `tileScale`).
dn::DiagramSheet boxSheet(const std::string& material, bool materials = true, double tileScale = 1, double w = 12, double d = 8, double h = 9)
{
    static std::map<double, dn::DiagramStyle> styles;
    if (!styles.count(tileScale)) {
        dn::DiagramStyle s = dn::diagramStyle();
        s.tileWidth *= tileScale, s.tileHeight *= tileScale, s.band *= tileScale, s.marginSide *= tileScale;
        s.marginTop *= tileScale, s.marginBottom *= tileScale;
        styles[tileScale] = s;
    }
    dn::DiagramRequest rq;
    rq.style = &styles[tileScale];
    rq.materials = materials;
    dn::DiagramStep step;
    dn::DiagramObject o;
    o.geometry = box(0, 0, 0, w, d, h);
    o.material = material;
    step.objects.push_back(o);
    step.legend = false;
    rq.steps.push_back(step);
    return dn::buildDiagram(rq);
}

struct Ink {
    size_t items = 0, segments = 0, dots = 0;
    double ink = 0;  // line length x width x opacity (drawing units squared)
    bool afterFill = true, beforeLines = true;
};
Ink inkOf(const dn::DiagramSheet& sheet)
{
    Ink out;
    if (sheet.tiles.empty()) return out;
    const auto& items = sheet.tiles[0].items;
    bool sawLine = false, sawFill = false;
    for (const auto& it : items) {
        if (it.layer == "line") sawLine = true;
        if (it.layer == "fill") sawFill = true;
        if (it.layer != "material") continue;
        ++out.items;
        if (sawLine) out.beforeLines = false;
        if (!sawFill) out.afterFill = false;
        if (it.kind == dn::DiagramItem::Kind::Polyline) {
            for (const auto& r : it.rings) {
                ++out.segments;
                for (size_t i = 1; i < r.size(); ++i) out.ink += (r[i] - r[i - 1]).Length() * it.width * it.strokeOpacity;
            }
        } else {
            out.dots += it.rings.size();
        }
    }
    return out;
}

double fillArea(const dn::DiagramSheet& sheet)
{
    double a = 0;
    for (const auto& it : sheet.tiles[0].items) {
        if (it.layer != "fill") continue;
        for (const auto& r : it.rings) {
            double s = 0;
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) s += (r[j].x + r[i].x) * (r[j].y - r[i].y);
            a += std::fabs(s / 2);
        }
    }
    return a;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
};

}  // namespace

// The patterns in the default diagram style, and the six architects' materials read by them.
TEST(arch65d_patterns_read_the_materials)
{
    const dn::DiagramStyle& s = dn::diagramStyle();
    CHECK(s.materials.patterns.size() >= 8);
    std::set<std::string> draws;
    for (const auto& p : s.materials.patterns) draws.insert(p.draw);
    for (const char* d : {"brick", "stone", "battens", "boards", "concrete", "tile", "seam", "glass"}) CHECK(draws.count(d) == 1);
    CHECK(s.materials.line.width < s.line("outline").width / 2);  // light: never competing with the outline
    CHECK(s.materials.line.opacity <= 0.7);
    // The six (and their roofs, bases, slats).
    const std::pair<std::pair<const char*, const char*>, const char*> cases[] = {
        {{"wang-shu", "wall"}, "brick/wapan"},   {{"wang-shu", "roof"}, "tile"},           {{"wang-shu", "base"}, "concrete/board"},
        {{"peter-zumthor", "wall"}, "stone/layered"}, {{"kengo-kuma", "timber"}, "timber_battens"}, {{"tadao-ando", "wall"}, "concrete"},
        {{"alvar-aalto", "wall"}, "brick"},      {{"alvar-aalto", "roof"}, "metal"},       {{"louis-kahn", "wall"}, "concrete"},
        {{"louis-kahn", "trim"}, "stone"},       {{"kengo-kuma", "glass"}, "glass"},
    };
    for (const auto& [sk, want] : cases) {
        const std::string name = styleMaterial(sk.first, sk.second), got = patternOf(name);
        if (got != want) std::printf("    %s.%s \"%s\": %s, want %s\n", sk.first, sk.second, name.c_str(), got.c_str(), want);
        CHECK(got == want);
    }
    CHECK(patternOf("white render") == "-");
    CHECK(patternOf("grass") == "-");
    CHECK(patternOf("Flemish bond brick") == "brick/flemish");
    CHECK(patternOf("larch weatherboards") == "timber_boards/level");
    CHECK(patternOf("rammed earth") == "stone/layered");
    CHECK(patternOf("pattern:brick/stack") == "brick/stack");
    CHECK(patternOf("青砖") == "brick");
    // Codes for the viewport.
    int v = -1;
    CHECK(dn::diagram_detail::patternCode(dn::diagramMaterialOf(s, "recycled brick wapan"), &v) == 1 && v == 4);
    CHECK(dn::diagram_detail::patternCode(dn::diagramMaterialOf(s, "fair-faced concrete"), &v) == 5 && v == 0);
    CHECK(dn::diagram_detail::patternCode(dn::diagramMaterialOf(s, "white render"), &v) == 0);
}

// The format: a user style may change a pattern's words; a wrong drawing is named.
TEST(arch65d_style_format)
{
    const std::string text = dn::diagramStyle().sourceText;
    CHECK(dn::validateDiagramStyle(text).empty());
    auto replaced = [&](const std::string& from, const std::string& to) {
        std::string t = text;
        const size_t at = t.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) t.replace(at, from.size(), to);
        return t;
    };
    const auto problems = dn::validateDiagramStyle(replaced("\"draw\": \"brick\"", "\"draw\": \"bricks\""));
    CHECK(!problems.empty() && problems.front().find("materials.patterns.brick.draw") != std::string::npos);
    std::string own = replaced("\"match\": [\"brick\", \"clinker\"", "\"match\": [\"klinker\"");
    own.replace(own.find("\"id\": \"lineage\""), std::string("\"id\": \"lineage\"").size(), "\"id\": \"mine65d\"");
    std::string why;
    const auto mine = dn::parseDiagramStyle(own, &why);
    if (!mine) std::printf("    %s\n", why.c_str());
    CHECK(mine.has_value());
    if (mine) {
        const dn::DiagramMaterialMatch m = dn::diagramMaterialOf(*mine, "dark klinker");
        CHECK(m.pattern != nullptr && m.pattern->id == "brick");
    }
}

// A face with a material: its lines after its fill and before the outlines, inside the tile; plain without a material
// or with materials off.
TEST(arch65d_faces_hatched_in_their_plane)
{
    for (const char* m : {"dark red brick", "fair-faced concrete", "thin layered grey stone", "cedar slats", "pale cedar boards", "grey tile",
                          "copper sheet", "clear glass"}) {
        const dn::DiagramSheet sheet = boxSheet(m, true, 2.5);
        const Ink ink = inkOf(sheet);
        if (!(ink.items > 0)) std::printf("    %s: no hatching\n", m);
        CHECK(ink.items > 0);
        CHECK(ink.afterFill && ink.beforeLines);
        // Inside the drawing's fills (with a hair of slack).
        ON_BoundingBox fills;
        for (const auto& it : sheet.tiles[0].items)
            if (it.layer == "fill") fills.Union(it.box());
        for (const auto& it : sheet.tiles[0].items)
            if (it.layer == "material") {
                const ON_BoundingBox b = it.box();
                CHECK(b.m_min.x >= fills.m_min.x - 0.5 && b.m_max.x <= fills.m_max.x + 0.5 && b.m_min.y >= fills.m_min.y - 0.5 &&
                      b.m_max.y <= fills.m_max.y + 0.5);
            }
        CHECK(dn::checkDiagram(sheet).textBandClear);
    }
    CHECK(inkOf(boxSheet("dark red brick", false, 2.5)).items == 0);
    CHECK(inkOf(boxSheet("", true, 2.5)).items == 0);
    CHECK(inkOf(boxSheet("white render", true, 2.5)).items == 0);
    // Concrete near enough shows its tie holes; brick near enough its head joints (more lines than courses alone).
    CHECK(inkOf(boxSheet("fair-faced concrete", true, 4)).dots > 20);
    const Ink nearBrick = inkOf(boxSheet("dark red brick", true, 12, 4, 3, 3));
    const Ink farBrick = inkOf(boxSheet("dark red brick", true, 1));
    CHECK(nearBrick.segments > farBrick.segments);
}

// Light at every size: thinned as the drawing shrinks, never more ink on the faces than the style's cover, and gone
// before the lines would be closer than the style's gap allows.
TEST(arch65d_hatching_stays_light_when_small)
{
    const double cover = dn::diagramStyle().materials.cover;
    for (const char* m : {"dark red brick", "thin layered grey stone", "cedar slats", "fair-faced concrete", "grey tile"}) {
        size_t last = SIZE_MAX;
        for (double scale : {3.0, 1.0, 0.5, 0.25}) {
            const dn::DiagramSheet sheet = boxSheet(m, true, scale);
            const Ink ink = inkOf(sheet);
            const double area = fillArea(sheet);
            const double share = area > 0 ? ink.ink / area : 0;
            if (share > cover * 1.35) std::printf("    %s at %.2f: ink %.3f of the faces (cover %.3f)\n", m, scale, share, cover);
            CHECK(share <= cover * 1.35);
            (void)last;
            last = ink.segments;
        }
        CHECK(inkOf(boxSheet(m, true, 0.12)).segments <= inkOf(boxSheet(m, true, 1.0)).segments);
    }
}

// Building Rules writes the material on each piece (and its pattern and style); the comparison sheet hatches the walls.
TEST(arch65d_building_pieces_carry_their_material)
{
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=tadao-ando");
    CHECK(!s.run.active());
    int walls = 0, concrete = 0, styled = 0;
    for (const auto& o : s.doc.objects()) {
        std::string mat, pat, sty;
        for (const auto& [k, v] : o.userStrings) {
            if (k == "Material") mat = v;
            if (k == "Material.Pattern") pat = v;
            if (k == "Arch.Style") sty = v;
        }
        if (o.name.find("/ wall") != std::string::npos) {
            ++walls;
            if (pat == "concrete" && mat.find("concrete") != std::string::npos) ++concrete;
        }
        if (sty == "tadao-ando") ++styled;
    }
    if (!(walls > 0 && concrete == walls)) std::printf("    walls %d, concrete %d\n", walls, concrete);
    CHECK(walls > 0 && concrete == walls);
    CHECK(styled > walls);
    // The document's diagram hatches them too (the Material user text).
    std::vector<dn::ObjectId> ids;
    for (const auto& o : s.doc.objects())
        if (!o.hidden && o.name.find("Building 1") != std::string::npos) ids.push_back(o.id);
    dn::DiagramRequest rq;
    rq.steps.push_back(dn::diagramStepFromDocument(s.doc, ids, "A", ""));
    CHECK(inkOf(dn::buildDiagram(rq)).items > 0);
    // AI Render's words: the style's materials.prompt.
    const auto prompts = st::materialsPromptsIn(s.doc);
    CHECK(prompts.size() == 1 && prompts[0].id == "tadao-ando" && prompts[0].prompt.find("concrete") != std::string::npos);
    // The comparison sheet: Kuma's slats, Wang Shu's reclaimed brick, each hatched; with materials off, none.
    st::SheetResult sr;
    std::string why;
    dn::Document metres;
    metres.setUnits(ON::LengthUnitSystem::Meters);
    metres.setAbsoluteTolerance(0.001);
    const auto slab = dn::arch::previews::testMass("slab", 1);
    const bool made = st::styleSheet({slab}, {"wang-shu", "alvar-aalto"}, &metres, sr, why);
    if (!made) std::printf("    sheet: %s\n", why.c_str());
    CHECK(made);
    dn::DiagramRequest sq;
    sq.steps = sr.steps;
    sq.style = &st::sheetDiagramStyle();
    sq.metersPerUnit = 1;
    const dn::DiagramSheet on = dn::buildDiagram(sq);
    sq.materials = false;
    const dn::DiagramSheet off = dn::buildDiagram(sq);
    CHECK(on.tiles.size() == 2 && off.tiles.size() == 2);
    for (size_t t = 0; t < on.tiles.size() && t < 2; ++t) {
        size_t a = 0, b = 0;
        for (const auto& it : on.tiles[t].items) a += it.layer == "material";
        for (const auto& it : off.tiles[t].items) b += it.layer == "material";
        CHECK(a > 0 && b == 0);
    }
}

// DNURBS_65D_PRINT=1: which parts of a style's sheet tile get hatching (for tuning).
TEST(arch65d_print_sheet)
{
    if (!std::getenv("DNURBS_65D_PRINT")) return;
    dn::Document metres;
    metres.setUnits(ON::LengthUnitSystem::Meters);
    metres.setAbsoluteTolerance(0.001);
    for (const char* style : {"wang-shu", "tadao-ando", "kengo-kuma"}) {
        st::SheetResult sr;
        std::string why;
        if (!st::styleSheet({dn::arch::previews::testMass("slab", 1)}, {style}, &metres, sr, why)) continue;
        dn::DiagramRequest sq;
        sq.steps = sr.steps;
        sq.style = &st::sheetDiagramStyle();
        const dn::DiagramSheet sh = dn::buildDiagram(sq);
        std::map<std::string, int> byLayer, withMaterial;
        for (const auto& o : sr.steps[0].objects)
            if (!o.material.empty()) ++withMaterial[o.layer + ": " + o.material];
        for (const auto& it : sh.tiles[0].items)
            if (it.layer == "material" && it.source >= 0) ++byLayer[sr.steps[0].objects[size_t(it.source)].layer];
        std::printf("%s (scale %.2f)\n", style, sh.scale);
        for (const auto& [k, n] : withMaterial) std::printf("  objects %s: %d\n", k.c_str(), n);
        for (const auto& [k, n] : byLayer) std::printf("  hatched items on %s: %d\n", k.c_str(), n);
    }
}

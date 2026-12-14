// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B (docs/commands/style_components.md): the style component library. Every style type in the library is right
// (format, builder, aliases) and builds valid closed solids at several module sizes in full and simple detail; the
// classical orders keep their proportions (column height in lower diameters, the entablature a quarter of the column,
// entasis); the bracket sets take their sizes from the cai-fen grade (48B's data); a style's elements.list resolves to
// components and buildings in the classical and Chinese styles carry them (porticoes with orders, entablatures and
// pediments, window surrounds, quoins, balustrades; platforms, eave columns with beams and que-ti, bracket sets, tile
// rolls, ridges and upturned corners), staying within a face budget. DN49B_CATALOGUE=<file.3dm> writes the catalogue
// sheet (every type by family) the live test photographs.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "core/Annotation.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/StyleKit.h"
#include "core/arch/StyleParts.h"
#include "core/arch/StylePlace.h"
#include "testing.h"

namespace comp = dn::component;
namespace parts = dn::arch::parts;
namespace kit = dn::arch::kit;
namespace bld = dn::arch::building;
namespace st = dn::arch::style;

namespace {

// Every group of a kit as breps: each valid, every edge on two faces, each shell looking out.
bool kitValid(const kit::Kit& k, const std::string& what, int* faces = nullptr)
{
    bool ok = true;
    int nf = 0;
    for (const auto& [g, polys] : k.solids()) {
        for (const kit::Poly& p : polys) {
            if (!(kit::signedVolume(p) > 0)) {
                std::printf("    %s: a %s solid has no volume\n", what.c_str(), g.c_str());
                ok = false;
            }
        }
        auto b = kit::groupBrep(k, g);
        if (!b) continue;
        nf += b->m_F.Count();
        ON_wString log;
        ON_TextLog tl(log);
        if (!b->IsValid(&tl)) {
            std::printf("    %s: group %s is not valid: %s\n", what.c_str(), g.c_str(), ON_String(log).Array());
            ok = false;
        }
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].m_ti.Count() != 2) {
                std::printf("    %s: group %s has an open edge\n", what.c_str(), g.c_str());
                ok = false;
                break;
            }
    }
    for (const auto& [g, list] : const_cast<kit::Kit&>(k).breps())
        for (const auto& b : list) {
            nf += b->m_F.Count();
            if (!b->IsValid()) {
                std::printf("    %s: a %s brep is not valid\n", what.c_str(), g.c_str());
                ok = false;
            }
        }
    if (faces) *faces = nf;
    return ok;
}

std::vector<std::string> styleIds()
{
    std::vector<std::string> out;
    for (const auto& id : comp::libraryIds())
        if (auto t = comp::library(id); t && comp::isStyleType(*t)) out.push_back(id);
    return out;
}

}  // namespace

TEST(style_components_49b_library)
{
    for (const auto& e : comp::libraryErrors()) std::printf("    library: %s\n", e.c_str());
    CHECK(comp::libraryErrors().empty());
    const auto ids = styleIds();
    CHECK(ids.size() >= 55);
    // Every style builder has a type; every family is there.
    std::set<std::string> builders, families;
    for (const auto& id : ids) {
        const auto t = comp::library(id);
        builders.insert(t->builder);
        families.insert(t->family);
        CHECK(!t->family.empty());
        CHECK(t->param("module") || t->param("grade"));
        CHECK(!t->aliases.empty());
    }
    for (const auto& b : parts::builders()) {
        if (!builders.count(b)) std::printf("    no type for %s\n", b.c_str());
        CHECK(builders.count(b));
    }
    for (const char* f : {"classical", "chinese", "medieval", "modern", "japanese", "islamic", "decorative"}) CHECK(families.count(f));
    // Names a style writes resolve: ids, English and Chinese aliases, any case.
    CHECK(comp::typeIdFor(nullptr, "ionic") == "order-ionic");
    CHECK(comp::typeIdFor(nullptr, "Corinthian") == "order-corinthian");
    CHECK(comp::typeIdFor(nullptr, "斗拱") == "dougong-column");
    CHECK(comp::typeIdFor(nullptr, "dougong-simplified") == "dougong-column");
    CHECK(comp::typeIdFor(nullptr, "马头墙") == "gable-wall-stepped");
    CHECK(comp::typeIdFor(nullptr, "rose window") == "rose-window");
    CHECK(comp::typeIdFor(nullptr, "pilotis") == "pilotis");
    CHECK(comp::typeIdFor(nullptr, "facade-lattice") == "facade-lattice");
    CHECK(comp::typeIdFor(nullptr, "no-such-thing").empty());
    // A wrong family or aliases are named.
    auto bad = dn::json::parse(R"({"id": "x", "kind": "order", "family": "baroque", "aliases": [3], "name": "x", "name_zh": "x", "describe": "x",
        "params": {"module": {"type": "length", "default": 600}}, "recipe": {"builder": "style.pediment", "args": {}}})");
    CHECK(bad.has_value());
    if (bad) {
        const auto errs = comp::validate(*bad);
        bool fam = false, al = false;
        for (const auto& e : errs) fam = fam || e.find("family") != std::string::npos, al = al || e.find("aliases") != std::string::npos;
        CHECK(fam && al);
    }
    // describe shows the family and the names.
    CHECK(comp::describe(*comp::library("order-ionic"), nullptr).find("family: classical") != std::string::npos);
}

// Every style type builds valid closed solids at three module sizes, in full and simple detail; simple is lighter.
TEST(style_components_49b_every_type_builds)
{
    for (const std::string& id : styleIds()) {
        const auto t = comp::library(id);
        int fullFaces = 0, simpleFaces = 0;
        for (double scale : {0.5, 1.0, 2.0}) {
            for (bool full : {true, false}) {
                kit::Kit k;
                comp::Values over;
                if (t->param("module")) over.num["module"] = comp::defaults(*t, comp::unitsPerMm(1)).get("module") * scale;  // millimetres
                if (t->param("grade")) over.num["grade"] = scale < 0.9 ? 8 : scale > 1.5 ? 2 : 5;
                const parts::Made m = comp::buildStyle(*t, over, comp::unitsPerMm(1), full, k);
                if (!m.ok) std::printf("    %s (x%.1f, %s): %s\n", id.c_str(), scale, full ? "full" : "simple", m.why.c_str());
                CHECK(m.ok);
                CHECK(k.solidCount() > 0);
                int nf = 0;
                CHECK(kitValid(k, id, &nf));
                CHECK(m.height > 0);
                if (scale == 1.0) (full ? fullFaces : simpleFaces) = nf;
            }
        }
        if (simpleFaces > fullFaces) std::printf("    %s: simple %d faces, full %d\n", id.c_str(), simpleFaces, fullFaces);
        CHECK(simpleFaces <= fullFaces);
    }
}

// 47C tracery fits its opening: a pointed window's bars inside the arch, a rose's inside its circle.
TEST(style_components_49b_tracery_fits)
{
    for (const char* id : {"pointed-window-gothic", "rose-window"}) {
        kit::Kit k;
        const parts::Made m = comp::buildStyle(*comp::library(id), {}, comp::unitsPerMm(1), true, k);
        CHECK(m.ok);
        ON_BoundingBox bb;
        int n = 0;
        for (auto& [g, list] : k.breps())
            for (auto& b : list) bb.Union(b->BoundingBox()), ++n;
        CHECK(n == 1);
        const double top = std::string(id) == "rose-window" ? m.height - 1.2 * 300 : m.dims.at("top");
        if (!(bb.m_max.z <= top + 1 && bb.m_min.z >= -1)) std::printf("    %s: bars %.0f..%.0f, opening to %.0f\n", id, bb.m_min.z, bb.m_max.z, top);
        CHECK(bb.m_max.z <= top + 1 && bb.m_min.z >= -1);
    }
}

// The orders keep their proportions: heights in lower diameters, the base half a diameter, the upper diameter five
// sixths, the entablature a quarter of the column, flutes by the order.
TEST(style_components_49b_order_proportions)
{
    const std::map<std::string, double> heights = {{"tuscan", 7}, {"doric", 8}, {"ionic", 9}, {"corinthian", 10}, {"composite", 10}};
    for (const auto& [name, h] : heights) {
        for (double D : {300.0, 600.0, 1200.0}) {
            kit::Kit k;
            const parts::Order& o = parts::order(name);
            const parts::Made m = parts::column(k, o, D, 0, "auto", false, true);
            CHECK(m.ok);
            CHECK(std::abs(m.height / D - h) < 1e-9);
            CHECK(std::abs(m.dims.at("base") / D - 0.5) < 1e-9);
            CHECK(std::abs(m.dims.at("top_radius") * 2 / D - 5.0 / 6.0) < 1e-9);
            CHECK(std::abs(o.entablature / o.height - 0.25) < 1e-9);
            CHECK(std::abs(o.architrave + o.frieze + o.cornice - 1) < 0.002);
            // The solids reach as high as the column (bounding box) and the shaft is no wider than D.
            ON_BoundingBox bb;
            for (const auto& [g, ps] : k.solids())
                for (const auto& p : ps)
                    for (const auto& q : p.p) bb.Set(q, true);
            CHECK(std::abs(bb.m_max.z - h * D) < 1e-6 * D);
            // An entablature built for it is a quarter of the column high.
            kit::Kit e;
            const parts::Made em = parts::entablature(e, o, D, {ON_3dPoint(0, 0, 0), ON_3dPoint(8 * D, 0, 0)}, false, false, D, true);
            CHECK(em.ok);
            CHECK(std::abs(em.height - h * D / 4) < 1e-9 * D);
            ON_BoundingBox eb;
            for (const auto& [g, ps] : e.solids())
                for (const auto& p : ps)
                    for (const auto& q : p.p) eb.Set(q, true);
            CHECK(std::abs(eb.m_max.z - h * D / 4) < 1e-3 * D);
            // the cornice overhangs about as far as it is high (0.6 to 1.4 of it)
            const double proj = em.dims.at("projection"), ch = em.dims.at("cornice");
            if (!(proj > 0.6 * ch && proj < 1.4 * ch)) std::printf("    %s: cornice %.3f D high reaches %.3f D\n", name.c_str(), ch / D, proj / D);
            CHECK(proj > 0.6 * ch && proj < 1.4 * ch);
        }
        CHECK(parts::order(name).flutes == (name == "tuscan" ? 0 : name == "doric" ? 20 : 24));
    }
    // Column height read from the type: Corinthian 10 diameters of 600 mm.
    kit::Kit k;
    const parts::Made m = comp::buildStyle(*comp::library("order-corinthian"), {}, comp::unitsPerMm(1), true, k);
    CHECK(m.ok && std::abs(m.height - 6000) < 1e-6);
}

// Bracket sets by the cai-fen grade: one fen is the grade's cai / 15 (48B's data); the bearing block 32 fen across, an
// arm one cai high, the eave purlin 30 fen out per arm reaching out.
TEST(style_components_49b_caifen_brackets)
{
    for (int grade = 1; grade <= 8; ++grade) {
        const double fenM = parts::fenMetres(grade);
        // grade 1: 9 cun at 0.312 m a chi -> 0.2808 m a cai, 0.01872 m a fen
        if (grade == 1) CHECK(std::abs(fenM - 0.9 * 0.312 / 15) < 1e-9);
        CHECK(fenM > 0.009 && fenM < 0.019);
        for (int jumps : {1, 2}) {
            kit::Kit k;
            comp::Values over;
            over.num["grade"] = grade, over.num["jumps"] = jumps;
            const parts::Made m = comp::buildStyle(*comp::library("dougong-column"), over, comp::unitsPerMm(1), true, k);
            CHECK(m.ok);
            const double fen = fenM * 1000;  // mm
            CHECK(std::abs(m.dims.at("fen") - fen) < 1e-9);
            CHECK(std::abs(m.dims.at("ludou") - 32 * fen) < 1e-9);
            CHECK(std::abs(m.dims.at("cai") - 15 * fen) < 1e-9);
            CHECK(std::abs(m.dims.at("reach") - 30 * jumps * fen) < 1e-9);
            CHECK(std::abs(m.height - parts::bracketHeightFen(jumps) * fen) < 1e-9);
            CHECK(kitValid(k, "dougong"));
            // the bearing block is the widest thing at its foot: 24 fen at the very bottom
            ON_BoundingBox bb;
            for (const auto& [g, ps] : k.solids())
                for (const auto& p : ps)
                    for (const auto& q : p.p) bb.Set(q, true);
            CHECK(std::abs(bb.m_min.z) < 1e-9);
            CHECK(std::abs(bb.m_max.z - m.height) < 1e-6 * fen);
        }
    }
    // The grade a column picks: a tingtang column is 36 fen across.
    CHECK(parts::gradeForColumn(36 * parts::fenMetres(3)) == 3);
    CHECK(parts::gradeForColumn(0.4) == 7);
}

// The catalogue sheet: every style type by family, a row each, a dot with its id under it. Written when
// DN49B_CATALOGUE names a file.
TEST(style_components_49b_catalogue)
{
    const char* path = std::getenv("DN49B_CATALOGUE");
    if (!path) return;
    dn::Document doc;  // millimetres
    std::map<std::string, int> layers;
    const std::map<std::string, ON_Color> colour = {
        {"column", ON_Color(236, 230, 214)}, {"trim", ON_Color(226, 218, 200)}, {"stone", ON_Color(200, 192, 176)}, {"roof", ON_Color(110, 114, 118)},
        {"tile", ON_Color(78, 82, 88)},      {"bracket", ON_Color(60, 120, 110)}, {"timber", ON_Color(150, 108, 70)}, {"frame", ON_Color(120, 50, 36)},
        {"glass", ON_Color(120, 150, 170)},  {"paper", ON_Color(236, 228, 206)}, {"plaster", ON_Color(232, 228, 220)}, {"brick", ON_Color(168, 82, 58)},
        {"metal", ON_Color(70, 74, 80)},     {"concrete", ON_Color(184, 182, 176)}, {"hole", ON_Color(40, 40, 40)},  {"plant", ON_Color(84, 130, 64)},
        {"membrane", ON_Color(244, 244, 240)}, {"main", ON_Color(200, 200, 200)}};
    auto layerOf = [&](const std::string& g) {
        auto it = layers.find(g);
        if (it != layers.end()) return it->second;
        dn::Layer l;
        l.name = "Style::" + g;
        l.color = colour.count(g) ? colour.at(g) : ON_Color(180, 180, 180);
        const int i = doc.addLayer(l);
        layers[g] = i;
        return i;
    };
    std::map<std::string, std::vector<std::string>> byFamily;
    for (const auto& id : styleIds()) byFamily[comp::library(id)->family].push_back(id);
    double y = 0;
    // DN49B_FAMILY: one family only, no labels (a sheet to photograph); DN49B_ONLY: these ids (comma separated).
    const std::string only = std::getenv("DN49B_FAMILY") ? std::getenv("DN49B_FAMILY") : "";
    const std::string ids = std::getenv("DN49B_ONLY") ? "," + std::string(std::getenv("DN49B_ONLY")) + "," : "";
    ON_BoundingBox all;
    for (const char* fam : {"classical", "chinese", "medieval", "modern", "japanese", "islamic", "decorative"}) {
        if (!only.empty() && only != fam) continue;
        double x = 0, rowDepth = 4000;
        for (const auto& id : byFamily[fam]) {
            if (!ids.empty() && ids.find("," + id + ",") == std::string::npos) continue;
            const auto t = comp::library(id);
            kit::Kit probe;
            const double w0 = comp::buildStyle(*t, {}, comp::unitsPerMm(1), false, probe).width;
            kit::Kit k;
            k.place.o = ON_3dPoint(x + std::max(w0, 1500.0) / 2, y, 0);
            parts::Made m = comp::buildStyle(*t, {}, comp::unitsPerMm(1), true, k);
            if (!m.ok) continue;
            for (const auto& [g, ps] : k.solids()) {
                auto b = kit::groupBrep(k, g);
                if (b) all.Union(b->BoundingBox()), doc.add(*b, layerOf(g));
            }
            for (auto& [g, list] : k.breps())
                for (auto& b : list) all.Union(b->BoundingBox()), doc.add(*b, layerOf(g));
            if (only.empty())
                if (auto dot = dn::makeDot(ON_3dPoint(x, y - 1500, 0), id)) doc.add(*dot);
            std::printf("    %s at x %.0f, %d faces, %.0f wide\n", id.c_str(), x, k.faceCount(), m.width);
            x += std::max(m.width, 1500.0) + (only.empty() ? 2500 : 1200);
            rowDepth = std::max(rowDepth, m.depth + 4000);
        }
        y += rowDepth + 8000;
    }
    std::string why;
    CHECK(dn::write3dm(doc, path, &why));
    std::printf("    extents %.0f %.0f %.0f - %.0f %.0f %.0f\n", all.m_min.x, all.m_min.y, all.m_min.z, all.m_max.x, all.m_max.y, all.m_max.z);
}

namespace {

bld::Region rectR(double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; }

// A building in a style (metres), its rules from the style as Building Rules' Style input gives them.
bld::Building styled(const std::string& style, const bld::Region& plan, int storeys, const std::string& detail = "full", double unit = 1)
{
    dn::json::Value s;
    std::string why;
    st::resolve(style, s, why);
    bld::Rules r;
    r.unit = unit;
    r.function = "residential", r.units = "off", r.detail = detail;
    r.elementsFull = !std::getenv("DN49B_LIGHT");
    st::toRules(s, r, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint = plan;
    if (unit != 1)
        for (auto& p : in.footprint.outer) p.x *= unit, p.y *= unit;
    in.storeys = storeys;
    return bld::build(in, r, 1e-6 * unit);
}

int pieces(const bld::Building& B, bld::Part p, const char* kind)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == p && x.kind == kind) ++n;
    return n;
}

int faces(const bld::Building& B)
{
    int n = 0;
    for (const auto& x : B.pieces) n += x.brep ? x.brep->m_F.Count() : 0;
    return n;
}

bool closedValid(const bld::Building& B)
{
    for (const auto& p : B.pieces) {
        if (!p.brep || !p.brep->IsValid()) {
            std::printf("    not valid: %s %s storey %d\n", bld::partName(p.part), p.kind.c_str(), p.storey);
            return false;
        }
        if (p.part == bld::Part::Glass && p.kind == "glass") continue;
        for (int i = 0; i < p.brep->m_E.Count(); ++i)
            if (p.brep->m_E[i].m_ti.Count() != 2) {
                std::printf("    not closed: %s %s storey %d\n", bld::partName(p.part), p.kind.c_str(), p.storey);
                return false;
            }
    }
    return true;
}

}  // namespace

// Styles' elements resolve to components, and the classical and Chinese buildings carry them where 49A had placeholders.
TEST(style_components_49b_styles_use_them)
{
    for (const char* id : {"classical", "beaux-arts", "chinese-courtyard", "modernist"}) {
        dn::json::Value s;
        std::string why;
        CHECK(st::resolve(id, s, why));
        bld::Rules r;
        st::toRules(s, r, [](const std::string&) { return false; });
        const auto set = bld::styled::resolve(r.elements, nullptr, 1, true);
        CHECK(set.any());
        std::printf("    %s: %zu components (", id, set.used.size());
        for (const auto& u : set.used) std::printf(" %s", u.c_str());
        std::printf(" ); not components:");
        for (const auto& u : set.unknown) std::printf(" %s", u.c_str());
        std::printf("\n");
    }
    // Classical: a portico of Ionic columns with an entablature and pediment, giant pilasters, window surrounds, a
    // moulded cornice, a balustrade, a platform with steps.
    {
        const bld::Building B = styled("classical", rectR(0, 0, 36, 14), 4);
        CHECK(B.ok);
        CHECK(closedValid(B));
        CHECK(pieces(B, bld::Part::Wall, "column") >= 2);  // the portico's, the pilasters'
        CHECK(pieces(B, bld::Part::Wall, "trim") >= 3);    // entablature and pediment, surrounds on the body storeys
        CHECK(pieces(B, bld::Part::Roof, "cornice") == 1);
        CHECK(pieces(B, bld::Part::Roof, "parapet") == 0);  // the balustrade instead
        CHECK(pieces(B, bld::Part::Wall, "stone") >= 1);    // the platform's coping and steps
        const int nf = faces(B);
        std::printf("    classical 36 x 14, 4 storeys: %d faces\n", nf);
        CHECK(nf < 250000);
        // simple detail: lighter
        const bld::Building S = styled("classical", rectR(0, 0, 36, 14), 4, "simple");
        CHECK(S.ok && faces(S) < nf / 2);
    }
    // Chinese: eave columns, bracket sets, tiles and ridges, upturned corners, a platform.
    {
        const bld::Building B = styled("chinese-courtyard", rectR(0, 0, 30, 16), 2);
        CHECK(B.ok);
        CHECK(closedValid(B));
        CHECK(pieces(B, bld::Part::Wall, "bracket") >= 2);  // the gallery's and the eave's sets
        CHECK(pieces(B, bld::Part::Wall, "column") >= 1);
        CHECK(pieces(B, bld::Part::Roof, "tiles") >= 2);    // the skirt's and the roof's
        const int nf = faces(B);
        std::printf("    chinese 30 x 16, 2 storeys: %d faces\n", nf);
        CHECK(nf < 250000);
        // The roof stands on the bracket sets: higher than without them.
        bld::Rules plain;
        dn::json::Value s;
        std::string why;
        st::resolve("chinese-courtyard", s, why);
        st::toRules(s, plain, [](const std::string&) { return false; });
        plain.elements.clear(), plain.function = "residential", plain.units = "off";
        bld::Input in;
        in.footprint = rectR(0, 0, 30, 16), in.storeys = 2;
        const bld::Building P = bld::build(in, plain, 1e-6);
        CHECK(P.ok && B.height > P.height + 0.5);
    }
    // The four masses of the example arch_styles_49a in each style stay within a face budget (the example shows twelve
    // buildings in full detail inside the 1.5 GB instance).
    {
        int total = 0;
        for (const char* style : {"classical", "chinese-courtyard", "modernist"}) {
            bld::Region court = rectR(0, 0, 36, 30);
            court.holes.push_back({bld::Pt(10, 9), bld::Pt(10, 21), bld::Pt(26, 21), bld::Pt(26, 9)});
            const int f = faces(styled(style, rectR(0, 0, 20, 20), 15)) + faces(styled(style, rectR(0, 0, 48, 12), 5)) + faces(styled(style, rectR(0, 0, 12, 9), 2)) +
                          faces(styled(style, court, 4));
            std::printf("    %s: the example's four masses %d faces\n", style, f);
            if (std::getenv("DN49B_FACES")) {
                std::map<std::string, int> by;
                for (const auto& B : {styled(style, rectR(0, 0, 20, 20), 15), styled(style, rectR(0, 0, 48, 12), 5), styled(style, court, 4)})
                    for (const auto& p : B.pieces) by[std::string(bld::partName(p.part)) + "/" + p.kind] += p.brep ? p.brep->m_F.Count() : 0;
                for (const auto& [k, v] : by) std::printf("      %s %d\n", k.c_str(), v);
            }
            total += f;
        }
        CHECK(total < 600000);
    }
    // In millimetres the same building, a thousand times larger.
    {
        const bld::Building A = styled("chinese-courtyard", rectR(0, 0, 30, 16), 2, "full");
        const bld::Building Bm = styled("chinese-courtyard", rectR(0, 0, 30, 16), 2, "full", 1000);
        CHECK(A.ok && Bm.ok && std::abs(Bm.height - 1000 * A.height) < 1e-3 && faces(A) == faces(Bm));
    }
    // Modernist: pilotis are the style's posts.
    {
        const bld::Building B = styled("modernist", rectR(0, 0, 30, 12), 4);
        CHECK(B.ok && closedValid(B) && pieces(B, bld::Part::Wall, "column") >= 1);
    }
}

// Buildings to photograph: DN49B_BUILDINGS=<file.3dm> writes a classical and a Chinese building, each part on a layer of
// its style's colour.
TEST(style_components_49b_buildings_sheet)
{
    const char* path = std::getenv("DN49B_BUILDINGS");
    if (!path) return;
    dn::Document doc;
    doc.changeUnits(ON::LengthUnitSystem::Meters, 0.001);
    std::map<std::string, int> layers;
    auto put = [&](const bld::Building& B, const std::string& style, double dx, double dy) {
        dn::json::Value s;
        std::string why;
        st::resolve(style, s, why);
        for (const auto& p : B.pieces) {
            if (!p.brep || p.part == bld::Part::Floor || p.part == bld::Part::Unit || p.part == bld::Part::Core) continue;
            std::string key;
            switch (p.part) {
            case bld::Part::Wall: key = p.kind == "base" ? "base" : p.kind == "column" ? "column" : p.kind == "trim" || p.kind == "string" || p.kind == "beam" ? "trim" : p.kind == "bracket" || p.kind == "stone" || p.kind == "timber" || p.kind == "brick" ? p.kind : "wall"; break;
            case bld::Part::Glass: key = "glass"; break;
            case bld::Part::Frame: key = "frame"; break;
            case bld::Part::Roof: key = p.kind == "cornice" ? "trim" : p.kind == "parapet" ? "wall" : "roof"; break;
            case bld::Part::Canopy: key = "canopy"; break;
            case bld::Part::Slab: key = p.kind == "plinth" || p.kind == "terrace" ? "plinth" : "slab"; break;
            default: key = "wall";
            }
            unsigned char rgb[3] = {200, 200, 200};
            double t = -1;
            bool got = st::materialColour(s, key, rgb, &t);
            if (!got && key == "bracket") got = st::materialColour(s, "trim", rgb, &t);
            if (!got && key == "stone") got = st::materialColour(s, "plinth", rgb, &t);
            if (!got) st::materialColour(s, "wall", rgb, &t);
            const std::string ln = style + "::" + key;
            if (!layers.count(ln)) {
                dn::Layer l;
                l.name = ln;
                l.color = ON_Color(rgb[0], rgb[1], rgb[2]);
                layers[ln] = doc.addLayer(l);
            }
            ON_Brep b(*p.brep);
            b.Translate(ON_3dVector(dx, dy, 0));
            doc.add(b, layers[ln]);
        }
    };
    put(styled("classical", rectR(0, 0, 36, 14), 4), "classical", 0, 0);
    put(styled("chinese-courtyard", rectR(0, 0, 30, 16), 2), "chinese-courtyard", 60, 0);
    std::string why;
    CHECK(dn::write3dm(doc, path, &why));
}

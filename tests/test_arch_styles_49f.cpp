// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F (docs/commands/batch49_styles.md, "49F 做完"; docs/commands/arch_styles.md §12): styles for an AI.
//   phrases   how a style is said, English and Chinese: a style, an architect's period, a work, weights, layers from
//             one, changes ("but with a pitched roof"), a name the library lacks; the style made from them is valid.
//   own       styles outside the library: the document's (kept as document text, one undo step) and the user's
//             (a folder): found by id and name, inherited from, searched; a library id and a missing parent refused.
//   reverse   a facade read back: a drawn picture (pixels made here) and 48B's styled facade (Georgian): storeys, bays,
//             window kind and ratio, the axis; the nearest styles and a valid style of its own.
//   sheet     the comparison sheet: the same mass in three styles, a tile each, drawn in the diagram grammar.
#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <opennurbs.h>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/Proportion.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/ArchStylePhrase.h"
#include "core/arch/StyleReverse.h"
#include "core/arch/StyleSheet.h"
#include "testing.h"

namespace st = dn::arch::style;

namespace {

const st::Reading::Part* partOf(const st::Reading& r, const std::string& id, const std::string& layer = {})
{
    for (const auto& p : r.parts)
        if (p.id == id && p.layer == layer) return &p;
    return nullptr;
}

const st::Reading::Change* changeOf(const st::Reading& r, const std::string& layer, const std::string& field)
{
    for (const auto& c : r.changes)
        if (c.layer == layer && c.field == field) return &c;
    return nullptr;
}

void show(const st::Reading& r, const std::string& phrase)
{
    std::printf("    \"%s\": base %s, %zu parts, work %s, %zu changes, %zu unknown; mix \"%s\"\n", phrase.c_str(), r.base.c_str(), r.parts.size(),
                r.work.c_str(), r.changes.size(), r.unknown.size(), r.mixText().c_str());
}

std::shared_ptr<const ON_Geometry> box49f(double x0, double y0, double x1, double y1, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0),
                       ON_3dPoint(x0, y0, h), ON_3dPoint(x1, y0, h), ON_3dPoint(x1, y1, h), ON_3dPoint(x0, y1, h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// A facade drawn into pixels: a beige wall under a pitched roof (narrowing upward), dark openings in rows and columns.
st::Raster drawnFacade(int cols, int rows, int ow, int oh, bool ribbon = false)
{
    st::Raster r;
    r.w = 640, r.h = 440;
    r.rgb.assign(size_t(r.w) * size_t(r.h) * 3, 255);
    auto put = [&](int x, int y, int R, int G, int B) {
        unsigned char* p = &r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3];
        p[0] = (unsigned char)R, p[1] = (unsigned char)G, p[2] = (unsigned char)B;
    };
    const int x0 = 60, x1 = 580, y0 = 100, y1 = 420;  // the wall
    for (int y = 30; y < y0; ++y) {                   // the roof: a gable end, narrowing to the ridge
        const double t = double(y - 30) / double(y0 - 30);
        const int half = int(t * (x1 - x0) / 2);
        for (int x = (x0 + x1) / 2 - half; x < (x0 + x1) / 2 + half; ++x) put(x, y, 90, 70, 60);
    }
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) put(x, y, 225, 210, 185);
    const double bayPx = double(x1 - x0) / cols, stPx = double(y1 - y0) / rows;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < (ribbon ? 1 : cols); ++i) {
            const int cx = ribbon ? (x0 + x1) / 2 : int(x0 + (i + 0.5) * bayPx), cy = int(y0 + (j + 0.5) * stPx);
            const int w = ribbon ? (x1 - x0) - 40 : ow;
            for (int y = cy - oh / 2; y < cy + oh / 2; ++y)
                for (int x = cx - w / 2; x < cx + w / 2; ++x) put(x, y, 40, 55, 70);
        }
    return r;
}

}  // namespace

TEST(arch_styles_49f_phrases)
{
    {
        const std::string p = "in the style of Le Corbusier";
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.base == "le-corbusier" && r.unknown.empty() && r.changes.empty());
    }
    {
        const std::string p = "after Mies's Barcelona Pavilion";
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.work == "Barcelona Pavilion" && r.base == "mies-van-der-rohe-european" && r.workStyle == r.base && r.unknown.empty());
    }
    {
        const std::string p = "like Wright but with a pitched roof";
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.base == "frank-lloyd-wright");
        const auto* c = changeOf(r, "roof", "type");
        CHECK(c && c->value.s == "gable");
        dn::json::Value s;
        std::string why;
        CHECK(st::styleOf(r, s, why, "wright-pitched", p));
        CHECK(st::text(s, "roof", "type") == "gable" && s.str("id") == "wright-pitched" && st::validate(s).empty());
        if (!why.empty()) std::printf("    %s\n", why.c_str());
    }
    for (const std::string p : {"70% modern 30% Chinese", "七分现代三分中式", "modern 70%, chinese 30%", "现代七成，中式三成"}) {
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        const auto* a = partOf(r, "modernist");
        const auto* b = partOf(r, "chinese-courtyard");
        CHECK(a && b && std::fabs(a->weight - 0.7) < 1e-6 && std::fabs(b->weight - 0.3) < 1e-6 && r.base == "modernist");
        CHECK(r.mixText(true) == "chinese-courtyard:0.3" && r.mixText() == "chinese-courtyard 0.3");
        dn::json::Value s;
        std::string why;
        CHECK(st::styleOf(r, s, why));
    }
    for (const std::string p : {"Mies's facade with a Huizhou roof", "密斯的立面，加上徽派的屋顶"}) {
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.base == "mies-van-der-rohe" && partOf(r, "huizhou", "roof") && r.mixText(true) == ";roof=huizhou");
        dn::json::Value s, h;
        std::string why;
        CHECK(st::styleOf(r, s, why) && st::resolve("huizhou", h, why));
        CHECK(st::text(s, "roof", "type") == st::text(h, "roof", "type"));
    }
    for (const std::string p : {"七分现代主义、三分中式合院，屋顶整个用徽派的", "70% modernist, 30% Chinese courtyard, the roof entirely from Huizhou"}) {
        // the scoring agent's wording (card 49F, task s49_02): a layer word, a filler, then the name
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.base == "modernist" && partOf(r, "huizhou", "roof") && r.mixText(true) == "chinese-courtyard:0.3;roof=huizhou");
    }
    {
        const st::Reading r = st::readPhrase("late Corbusier");
        CHECK(r.base == "le-corbusier-late");
        const st::Reading r2 = st::readPhrase("密斯的美国时期");
        CHECK(r2.base == "mies-van-der-rohe-american");
        const st::Reading r3 = st::readPhrase("参考赖特的风格");
        CHECK(r3.base == "frank-lloyd-wright" && r3.unknown.empty());
    }
    {
        const std::string p = "像赖特那样，但用平屋顶，不要阳台，红砖";
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.base == "frank-lloyd-wright");
        const auto* roof = changeOf(r, "roof", "type");
        const auto* balc = changeOf(r, "elements", "balconies");
        const auto* wall = changeOf(r, "materials", "wall");
        CHECK(roof && roof->value.s == "flat" && balc && balc->value.s == "none" && wall && wall->value.str("name") == "red brick");
    }
    {
        const std::string p = "in the style of Peter Smithson-Gray";
        const st::Reading r = st::readPhrase(p);
        show(r, p);
        CHECK(r.unknown.size() == 1 && r.unknown.front() == "peter smithson-gray" && r.base.empty());
        dn::json::Value s;
        std::string why;
        CHECK(!st::styleOf(r, s, why) && why.find("not in the library") != std::string::npos);
        const std::string t = st::readingText(r, p);
        CHECK(t.find("Not in the library") != std::string::npos && t.find("describe_style name=schema") != std::string::npos);
    }
    {
        // the reading's text names the command line and the node's inputs
        const std::string p = "70% modern 30% Chinese";
        const std::string t = st::readingText(st::readPhrase(p), p);
        CHECK(t.find("ArchStyle Style=modernist Mix=chinese-courtyard:0.3") != std::string::npos);
        CHECK(t.find("Mix=\"chinese-courtyard 0.3\"") != std::string::npos);
    }
    {
        // in a UTF-8 locale (as the app runs) bytes of Chinese words are no spaces or letters (格 holds 0xA0)
        const std::string was = std::setlocale(LC_ALL, nullptr);
        std::setlocale(LC_ALL, "en_US.UTF-8");
        const st::Reading r = st::readPhrase("路易斯·康风格");
        const auto f = st::find("路易斯·康风格");
        std::setlocale(LC_ALL, was.c_str());
        CHECK(r.base == "louis-kahn");
        auto validUtf8 = [](const std::string& s) {
            for (size_t i = 0; i < s.size();) {
                const unsigned char c = static_cast<unsigned char>(s[i]);
                const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
                if (!n || i + n > s.size()) return false;
                for (size_t k = 1; k < n; ++k)
                    if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
                i += n;
            }
            return true;
        };
        for (const auto& x : f) CHECK(validUtf8(x.why));  // no word cut inside a character (the "matched �" seen)
    }
    {
        // plain words with no style named read nothing (find_styles answers them as before)
        const st::Reading r = st::readPhrase("tall glass");
        CHECK(r.parts.empty() && r.work.empty() && r.unknown.empty());
        CHECK(st::readPhrase("").empty());
    }
}

TEST(arch_styles_49f_own)
{
    namespace fs = std::filesystem;
    st::setOwnStyles(st::Origin::Document, {});
    st::setOwnStyles(st::Origin::User, {});
    dn::Document doc;
    // A style for an architect the library lacks: a parent, the differences.
    const std::string text = R"({"id": "peter-sample", "parent": "brutalism",
        "about": {"name": "Peter Sample", "name_zh": "彼得·样本", "aliases": ["Sample"], "summary": "Brick and concrete bars.",
                  "works": [{"name": "Sample Hall", "year": "1970", "place": "Nowhere", "features": ["a long bar"], "overrides": {"roof": {"type": "flat"}}}]},
        "materials": {"wall": {"name": "red brick", "colour": "#9a4b35"}}})";
    const auto v = dn::json::parse(text);
    CHECK(v.has_value());
    std::string why;
    CHECK(st::putInDocument(doc, *v, why));
    if (!why.empty()) std::printf("    %s\n", why.c_str());
    CHECK(st::documentStyleTexts(doc).size() == 1);
    dn::json::Value s;
    CHECK(st::resolve("peter-sample", s, why) && st::resolve("Sample", s, why) && st::resolve("彼得·样本", s, why));
    CHECK(st::originOf("peter-sample") == st::Origin::Document);
    const auto* chain = s.get("_chain");
    CHECK(chain && chain->items.size() >= 3 && chain->items[1].s == "brutalism");
    CHECK(st::describe(s).find("this document's own style") != std::string::npos);
    const auto found = st::find("Peter Sample");
    CHECK(!found.empty() && found.front().id == "peter-sample");
    const auto works = st::stylesWithWork("Sample Hall");
    CHECK(works.size() == 1 && works.front() == "peter-sample");
    // A child of it (written in the document too) inherits from it.
    CHECK(st::putInDocument(doc, *dn::json::parse(R"({"id": "peter-sample-late", "parent": "peter-sample", "roof": {"type": "gable"}})"), why));
    CHECK(st::resolve("peter-sample-late", s, why) && st::text(s, "roof", "type") == "gable");
    CHECK(s.get("materials") && s.get("materials")->get("wall") && s.get("materials")->get("wall")->str("name") == "red brick");
    // Refused: a library id, a missing parent, a mistake in the format.
    CHECK(!st::putInDocument(doc, *dn::json::parse(R"({"id": "classical", "roof": {"type": "flat"}})"), why) && why.find("library") != std::string::npos);
    CHECK(!st::putInDocument(doc, *dn::json::parse(R"({"id": "x-y", "parent": "no-such-style"})"), why) && why.find("parent") != std::string::npos);
    CHECK(!st::putInDocument(doc, *dn::json::parse(R"({"id": "x-z", "roof": {"type": "dome"}})"), why) && why.find("roof.type") != std::string::npos);
    // One undo step each: undo takes the child away, and the lookups follow once synced.
    CHECK(doc.undo());
    st::syncDocument(doc);
    CHECK(!st::resolve("peter-sample-late", s, why) && st::resolve("peter-sample", s, why));
    // Saved to the user's folder: every document finds it; the folder read again.
    const fs::path folder = fs::temp_directory_path() / "dn49f_styles";
    fs::remove_all(folder);
    st::setUserFolder(folder.string());
    std::string path;
    CHECK(st::saveToUser("peter-sample", path, why) && fs::exists(path));
    CHECK(!st::saveToUser("classical", path, why) && why.find("library") != std::string::npos);
    dn::Document other;
    st::syncDocument(other);  // a new document: the document's own gone, the saved one still there
    CHECK(st::resolve("peter-sample", s, why) && st::originOf("peter-sample") == st::Origin::User);
    CHECK(st::ownList().find("[saved: yours]") != std::string::npos);
    {
        std::ofstream bad(folder / "broken.json");
        bad << "{ not json";
    }
    const auto problems = st::loadUserStyles(folder.string());
    CHECK(problems.size() == 1 && st::resolve("peter-sample", s, why));
    CHECK(st::removeUserStyle(folder.string(), "peter-sample", why) && !st::resolve("peter-sample", s, why));
    // A library style's id is never shadowed.
    CHECK(!st::setOwnStyles(st::Origin::User, {R"({"id": "modernist"})"}).empty());
    st::setOwnStyles(st::Origin::Document, {});
    st::setOwnStyles(st::Origin::User, {});
    st::setUserFolder({});
    fs::remove_all(folder);
}

TEST(arch_styles_49f_reverse)
{
    // A drawn facade: 5 bays, 4 storeys of punched windows, a pitched roof; the wall 15 m high.
    st::FacadeOptions o;
    o.height = 15;
    const st::FacadeRead fr = st::readFacade(drawnFacade(5, 4, 40, 50), o);
    CHECK(fr.ok);
    if (!fr.ok) std::printf("    %s\n", fr.why.c_str());
    CHECK(std::abs(fr.wall[0] - 60) <= 2 && std::abs(fr.wall[2] - 580) <= 2 && std::abs(fr.wall[1] - 100) <= 3 && std::abs(fr.wall[3] - 420) <= 2);
    CHECK(fr.openings.size() == 20 && fr.roofNarrows && fr.scaleFrom == "height");
    const st::Measured m = st::measure(fr.layout, fr.roofNarrows);
    std::printf("    drawn: %d storeys of %.2f m, %d bays of %.2f m, %s %.2f, shape %.2f, sym %d, ratios %zu\n", m.storeys, m.storey, m.bays, m.bay, m.window.c_str(),
                m.windowRatio, m.windowShape, int(m.symmetric), m.ratios.size());
    CHECK(m.storeys == 4 && m.rows == 4 && m.columns == 5 && std::fabs(m.storey - 3.75) < 0.1 && std::fabs(m.bay - 15.0 * 520 / 320 / 5) < 0.1);
    CHECK(m.window == "punched" && m.symmetric && m.verticalAlign && m.roof == "pitched");
    CHECK(std::fabs(m.windowRatio - 20.0 * 40 * 50 / (520.0 * 320)) < 0.02 && std::fabs(m.windowShape - 1.25) < 0.05);
    st::ReverseResult res;
    std::string why;
    CHECK(st::styleFromFacade(m, "red brick", "drawn-house", res, why));
    CHECK(res.nearest.size() == 5 && res.style.str("id") == "drawn-house" && !res.style.str("parent").empty());
    CHECK(st::text(res.style, "composition", "window") == "punched" && st::validate(res.style).empty());
    dn::json::Value whole;
    CHECK(st::resolve(dn::json::write(res.style), whole, why));
    CHECK(st::text(whole, "materials", "wall").empty() && whole.get("materials")->get("wall")->str("name") == "red brick");
    CHECK(st::text(whole, "roof", "type") != "flat");  // the picture shows a pitched roof
    // A ribbon facade reads as ribbon windows, no bays.
    const st::FacadeRead rb = st::readFacade(drawnFacade(5, 3, 40, 30, true), st::FacadeOptions{});
    const st::Measured mr = st::measure(rb.layout);
    CHECK(rb.ok && mr.window == "ribbon" && mr.rows == 3 && rb.scaleFrom == "guess");
    // 48B's styled facade (Building Rules in metres, Georgian): the numbers come back near the style's.
    dn::proportion::Layout gl;
    CHECK(dn::proportion::styledFacade("georgian", gl, why));
    const st::Measured g = st::measure(gl);
    std::printf("    georgian facade: %d storeys of %.2f m (ground %.2f), %d bays of %.2f m, %s %.2f, shape %.2f, sym %d\n", g.storeys, g.storey, g.ground, g.bays,
                g.bay, g.window.c_str(), g.windowRatio, g.windowShape, int(g.symmetric));
    CHECK(std::fabs(g.storey - 3.2) < 0.25 && std::fabs(g.bay - 2.8) < 0.45 && g.window == "punched" && g.symmetric);
    st::ReverseResult gr;
    CHECK(st::styleFromFacade(g, "", "", gr, why));
    bool near = false;
    for (const auto& [id, w] : gr.nearest) near = near || id == "georgian" || id == "classical" || id == "palladian" || id == "neoclassical";
    std::printf("    nearest: %s, %s, %s\n", gr.nearest[0].first.c_str(), gr.nearest[1].first.c_str(), gr.nearest[2].first.c_str());
    CHECK(near);
}

TEST(arch_styles_49f_sheet)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    const std::vector<std::shared_ptr<const ON_Geometry>> masses = {box49f(0, 0, 20000, 12000, 9000)};
    st::SheetResult sr;
    std::string why;
    CHECK(st::styleSheet(masses, {"classical", "modernist", "chinese-courtyard", "no-such-style"}, &doc, sr, why));
    CHECK(sr.steps.size() == 3 && sr.styles.size() == 3 && !sr.notes.empty() && sr.notes.front().find("no-such-style") != std::string::npos);
    CHECK(sr.steps[0].title.rfind("CLASSICAL", 0) == 0 && sr.steps[0].title.find("古典") != std::string::npos);
    for (const auto& s : sr.steps) CHECK(s.objects.size() > 10);
    std::printf("    sheet: %lld faces in 3 buildings\n", sr.faces);
    CHECK(sr.faces < 60000);
    dn::DiagramRequest rq;
    rq.steps = sr.steps;
    rq.metersPerUnit = 0.001;
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    CHECK(sheet.tiles.size() == 3);
    const dn::DiagramCheck c = dn::checkDiagram(sheet, &rq);
    if (!c.ok()) std::printf("    check: %s\n", c.problems.front().c_str());
    CHECK(c.ok());
    // a mix as base+other:weight
    CHECK(st::styleSheet(masses, {"modernist+chinese-courtyard:0.3"}, &doc, sr, why) && sr.steps.size() == 1);
    CHECK(!st::styleSheet({}, {"classical"}, &doc, sr, why));
    CHECK(st::defaultSheetStyles(40).size() == 4);
}

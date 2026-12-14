// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D (docs/commands/batch61_form_styles.md "61D"): form languages for an AI. How a language is said (names,
// people, families, plain words, weights, uses; questions asked back, unknown names said back); a mix keeps the lighter
// language's own operations; languages written on the spot (checked: the format, the operations, the method-only rule;
// kept in the document and the user's folder); the window's groups; the comparison sheet (test shapes, tiles, labels that
// do not overlap); a language read back from a picture (holes, corners and tiers, split lines, taper, the third side
// said as a guess, the order by level, a storyboard draft); intent op=mass with a sculptor's manner (a pavilion), with
// its questions, and batch 59's own phrases unchanged.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormReverse.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/FormStyleOwn.h"
#include "core/FormStylePhrase.h"
#include "core/StyleFit.h"
#include "core/arch/ArchIntent.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace fs = dn::style;
namespace fm = dn::form;
namespace sy = dn::form::say;
namespace rv = dn::form::reverse;
using Json = dn::json::Value;

namespace {

Json J(const std::string& t) { return *dn::json::parse(t); }

double share(const sy::Reading& r, const std::string& id)
{
    for (const auto& p : r.parts)
        if (p.id == id) return p.weight;
    return -1;
}

bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }

// A picture: white, with shapes painted in.
struct Pic {
    rv::Raster r;
    Pic(int w, int h)
    {
        r.w = w, r.h = h;
        r.rgb.assign(size_t(w) * size_t(h) * 3, 255);
    }
    void px(int x, int y, int g)
    {
        if (x < 0 || y < 0 || x >= r.w || y >= r.h) return;
        unsigned char* p = &r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3];
        p[0] = p[1] = p[2] = (unsigned char)g;
    }
    // A rectangle with each corner rounded by its own radius (tl, tr, br, bl).
    void roundRect(int x0, int y0, int x1, int y1, const int rad[4], int g)
    {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                bool in = true;
                const int cx[4] = {x0 + rad[0], x1 - rad[1], x1 - rad[2], x0 + rad[3]}, cy[4] = {y0 + rad[0], y0 + rad[1], y1 - rad[2], y1 - rad[3]};
                const bool left = x < cx[0] || x < cx[3], right = x > cx[1] || x > cx[2];
                (void)left, (void)right;
                if (x < cx[0] && y < cy[0]) in = std::hypot(x - cx[0], y - cy[0]) <= rad[0];
                if (x > cx[1] && y < cy[1]) in = std::hypot(x - cx[1], y - cy[1]) <= rad[1];
                if (x > cx[2] && y > cy[2]) in = std::hypot(x - cx[2], y - cy[2]) <= rad[2];
                if (x < cx[3] && y > cy[3]) in = std::hypot(x - cx[3], y - cy[3]) <= rad[3];
                if (in) px(x, y, g);
            }
    }
    void disc(int cx, int cy, int rad, int g)
    {
        for (int y = cy - rad; y <= cy + rad; ++y)
            for (int x = cx - rad; x <= cx + rad; ++x)
                if (std::hypot(x - cx, y - cy) <= rad) px(x, y, g);
    }
    void hline(int x0, int x1, int y, int g, int thick = 2)
    {
        for (int t = 0; t < thick; ++t)
            for (int x = x0; x <= x1; ++x) px(x, y + t, g);
    }
};

}  // namespace

TEST(form61d_phrases_read_into_languages)
{
    // The card's three phrases.
    sy::Reading r = sy::read("做成硬表面，像工业产品那样克制");
    CHECK(r.family == "hard-surface" && r.parts.size() == 1 && r.parts[0].id == "restrained-industrial" && r.ask.empty() && r.unknown.empty());
    r = sy::read("有机硬表面，七分流线三分机械");
    CHECK(r.family == "organic-hard-surface" && r.parts.size() == 2);
    CHECK(std::fabs(share(r, "streamline") - 0.7) < 1e-9 && std::fabs(share(r, "biomechanical") - 0.3) < 1e-9);
    CHECK(r.base() == "streamline" && r.mixText() == "biomechanical 0.3" && r.mixText(true) == "biomechanical:0.3");
    r = sy::read("参考塞拉的手法做一个入口雕塑");
    CHECK(r.parts.size() == 1 && r.parts[0].id == "steel-band" && r.use == "entrance sculpture" && r.scale == "walk-in" && r.unknown.empty());
    // English, weights after the names, a person's own language over one that only refers to them.
    r = sy::read("streamline 70%, military 30%");
    CHECK(r.parts.size() == 2 && std::fabs(share(r, "streamline") - 0.7) < 1e-9 && share(r, "military-heavy") > 0.29);
    r = sy::read("70% streamline 30% hard surface mechanical");
    CHECK(std::fabs(share(r, "streamline") - 0.7) < 1e-9 && std::fabs(share(r, "military-heavy") - 0.3) < 1e-9);
    CHECK(sy::read("like Colani").parts.front().id == "luigi-colani");
    CHECK(sy::read("after Hepworth").parts.front().id == "barbara-hepworth");
    CHECK(sy::read("less but better").parts.front().id == "dieter-rams");  // two languages share the alias: the child (more specific)
    CHECK(sy::read("像拉姆斯那样").parts.front().id == "dieter-rams");
    CHECK(sy::read("a pavilion of Serra's steel bands").pavilion);
    CHECK(sy::read("三成摩尔，七成赫普沃斯").base() == "barbara-hepworth");
    CHECK(std::fabs(share(sy::read("百分之四十科拉尼，百分之六十流线型"), "luigi-colani") - 0.4) < 1e-9);
    // A family alone: its plainest language, said so.
    r = sy::read("做成有机硬表面");
    CHECK(r.parts.size() == 1 && r.parts[0].how == "family" && r.parts[0].id == "organic-essentialism");
    // A plain word with no family: asked, nothing guessed.
    r = sy::read("要有机械感");
    CHECK(!r.ask.empty() && r.candidates.size() >= 2 && r.parts.empty());
    Json out;
    std::string why;
    CHECK(!sy::languageOf(r, out, why) && why.rfind("ask:", 0) == 0);
    // A sculpture with no manner: asked; a name not in the library: said back.
    r = sy::read("做一个雕塑");
    CHECK(!r.ask.empty() && std::find(r.candidates.begin(), r.candidates.end(), "henry-moore") != r.candidates.end());
    r = sy::read("参考鲁道夫斯坦纳的手法做一个雕塑");
    CHECK(!r.unknown.empty() && has(r.unknown.front(), "鲁道夫斯坦纳"));
    r = sy::read("in the style of Peter Smithson");
    CHECK(!r.unknown.empty() && r.unknown.front() == "Peter Smithson");
    // The table and the lines to use.
    const std::string t = sy::readingText(sy::read("有机硬表面，七分流线三分机械"), "有机硬表面，七分流线三分机械");
    CHECK(has(t, "| streamline") && has(t, "70%") && has(t, "30%") && has(t, "FormStyle Style=streamline Mix=biomechanical:0.3") &&
          has(t, "intent op=form_style") && has(t, "compare_styles kind=form"));
    // The language said: a mix whose lighter part brings its own operations (biomechanical's ribs) after the heaviest's.
    CHECK(sy::languageOf(sy::read("有机硬表面，七分流线三分机械"), out, why, "my-mix", "有机硬表面，七分流线三分机械"));
    CHECK(out.str("id") == "my-mix" && fs::text(out, "about", "summary") == "有机硬表面，七分流线三分机械");
    Json ops;
    CHECK(fm::opsOf(out, Json::object(), ops, why));
    bool rib = false, from = false;
    for (const Json& o : ops.items) rib = rib || o.str("op") == "rib", from = from || has(o.str("_from"), "biomechanical");
    CHECK(rib && from && ops.items.front().str("op") == "proportion");
    // The entrance sculpture's grounding laid on.
    CHECK(sy::languageOf(sy::read("参考塞拉的手法做一个入口雕塑"), out, why) && fs::text(out, "grounding", "scale") == "walk-in");
}

TEST(form61d_mix_keeps_the_lighter_ops_unless_the_sequence_is_taken)
{
    Json base, mixed;
    std::string why;
    fs::Mix m;
    CHECK(fs::forms().resolve("restrained-industrial", base, why));
    CHECK(fs::forms().readMix("military-heavy 0.3", m, why) && fs::forms().mix(base, m, mixed, why));
    std::vector<std::string> ops;
    for (const Json& o : mixed.get("sequence")->get("ops")->items) ops.push_back(o.str("op"));
    CHECK(std::count(ops.begin(), ops.end(), "boss") == 1 || std::count(ops.begin(), ops.end(), "chamfer") == 1);
    CHECK(ops.front() == "proportion");  // the heaviest's own first (61F: the golden block)
    // A small share brings nothing.
    CHECK(fs::forms().readMix("military-heavy 0.1", m, why) && fs::forms().mix(base, m, mixed, why));
    CHECK(mixed.get("sequence")->get("ops")->items.size() == base.get("sequence")->get("ops")->items.size());
    // The sequence taken whole from one: that one's only.
    CHECK(fs::forms().readMix("military-heavy 0.4; sequence=restrained-industrial", m, why) && fs::forms().mix(base, m, mixed, why));
    CHECK(mixed.get("sequence")->get("ops")->items.size() == base.get("sequence")->get("ops")->items.size());
}

TEST(form61d_own_languages_written_checked_kept)
{
    dn::Document doc;
    const Json good = J(R"({"id": "Wave Bench Studio", "parent": "organic-essentialism",
        "about": {"name": "Wave bench studio", "name_zh": "波浪长凳工作室", "family": "organic-hard-surface",
                  "principles": ["one long surface that rises and dips", "openings grow out of the skin"],
                  "works": [{"name": "a park bench", "features": ["the seat flows into the back as one sheet"]}]},
        "sequence": {"ops": [{"op": "proportion"}, {"op": "bend", "angle": 25}, {"op": "fillet", "on": "all", "size": 0.3}]},
        "recognition": {"criteria": [{"measure": "elongation", "min": 2}, {"measure": "hard_edge_share", "max": 0.3}, {"measure": "fillet_share", "min": 0.1}]}})");
    Json clean;
    std::string why;
    CHECK(fm::own::checkOwn(good, clean, why) && clean.str("id") == "wave-bench-studio");
    // Refused: a library id, a work's size, a copy, an operation the executor does not know, a format mistake.
    Json bad = good;
    bad.set("id", Json::string("dieter-rams"));
    CHECK(!fm::own::checkOwn(bad, clean, why) && has(why, "library form language"));
    bad = J(R"({"id": "x-one", "parent": "streamline", "about": {"works": [{"name": "a chair", "features": ["seat 450 mm high, 1.2 m long"]}]}})");
    CHECK(!fm::own::checkOwn(bad, clean, why) && has(why, "never a work's dimensions"));
    bad = J(R"({"id": "x-two", "parent": "streamline", "about": {"principles": ["an exact copy of the famous lamp"]}})");
    CHECK(!fm::own::checkOwn(bad, clean, why) && has(why, "copy"));
    bad = J(R"({"id": "x-three", "parent": "streamline", "sequence": {"ops": [{"op": "melt"}]}})");
    CHECK(!fm::own::checkOwn(bad, clean, why));
    bad = J(R"({"id": "x-four", "parent": "no-such-parent"})");
    CHECK(!fm::own::checkOwn(bad, clean, why) && has(why, "no-such-parent"));
    CHECK(!fm::own::adviceOn(J(R"({"id": "a"})")).empty());
    // Into the document: one undo step, found by id and name, in the own group.
    CHECK(fm::own::putInDocument(doc, good, why));
    Json s;
    CHECK(fs::forms().resolve("wave-bench-studio", s, why) && fs::forms().originOf("wave-bench-studio") == fs::Origin::Document);
    CHECK(fs::forms().resolve("波浪长凳工作室", s, why));
    CHECK(sy::groupOf("wave-bench-studio") == "own");
    CHECK(has(fm::own::ownList(), "wave-bench-studio") && has(fm::own::ownList(), "[this document's]"));
    CHECK(sy::read("像波浪长凳工作室那样").parts.front().id == "wave-bench-studio");  // said by its name too
    // It runs (the executor's operations), like a library language.
    const auto box = fm::testShape("box");
    CHECK(box != nullptr);
    const fm::LanguageRun run = fm::runLanguage(*box, "wave-bench-studio", 0.001, testing::loadScaled(12), testing::loadScaled(30));
    CHECK(run.ok && run.done >= 2 && run.fit.total() == 3);
    CHECK(doc.undo());
    fm::own::syncDocument(doc);
    CHECK(!fs::forms().resolve("wave-bench-studio", s, why));
    // The user's folder: saved, read back, removed.
    const std::string folder = (std::filesystem::temp_directory_path() / "dn_form61d_user").string();
    std::filesystem::remove_all(folder);
    std::string path;
    CHECK(fm::own::saveUserStyle(folder, good, path, why) && std::filesystem::exists(path));
    CHECK(fs::forms().originOf("wave-bench-studio") == fs::Origin::User);
    CHECK(fm::own::removeUserStyle(folder, "wave-bench-studio", why) && !fs::forms().resolve("wave-bench-studio", s, why));
    fm::own::loadUserStyles("");
    std::filesystem::remove_all(folder);
}

TEST(form61d_groups_for_the_window)
{
    CHECK(sy::groupOf("restrained-industrial") == "hard-surface");
    CHECK(sy::groupOf("streamline") == "organic-hard-surface");
    CHECK(sy::groupOf("steel-band") == "sculpture");
    CHECK(sy::groupOf("pierced-mass") == "sculpture");
    CHECK(sy::groupOf("dieter-rams") == "designer" && sy::groupOf("hadid-objects") == "designer" && sy::groupOf("luigi-colani") == "designer");
    CHECK(sy::groupOf("henry-moore") == "sculptor" && sy::groupOf("constantin-brancusi") == "sculptor" && sy::groupOf("isamu-noguchi") == "sculptor");
    int designers = 0, sculptors = 0;
    for (const std::string& id : fs::forms().libraryIds()) designers += sy::groupOf(id) == "designer", sculptors += sy::groupOf(id) == "sculptor";
    CHECK(designers == 7 && sculptors == 4);
}

TEST(form61d_comparison_sheet)
{
    for (const std::string& n : fm::testShapeNames()) {
        const auto g = fm::testShape(n);
        CHECK(g != nullptr);
        if (!g) continue;
        ON_BoundingBox b;
        g->GetBoundingBox(b, false);
        if (n == "box") CHECK(std::fabs(b.Diagonal().x - 120) < 1e-6 && std::fabs(b.Diagonal().z - 24) < 1e-6);
    }
    const auto scaled = fm::testShape("box", 0.001);
    ON_BoundingBox sb;
    scaled->GetBoundingBox(sb, false);
    CHECK(std::fabs(sb.Diagonal().x - 0.12) < 1e-9);
    CHECK(fm::testShape("pyramid") == nullptr);
    // Four languages (one a mix, one a long name) on the box: a tile each, style_fit in the caption.
    const auto box = fm::testShape("box");
    fm::FormSheetResult sr;
    std::string why;
    CHECK(fm::formSheet(*box, {"restrained-industrial", "military-heavy", "dieter-rams", "streamline+biomechanical:0.3"}, 0.001, sr, why,
                        testing::loadScaled(10), testing::loadScaled(20), testing::loadScaled(70)));  // card 75D: wall-time limits, by the load
    CHECK(sr.runs.size() == 4 && sr.steps.size() == 4);
    for (const auto& r : sr.runs) CHECK(r.ok && r.result && r.fit.total() >= 3);
    CHECK(has(sr.steps[0].caption, "fit ") && has(sr.steps[0].caption, "steps"));
    CHECK(sr.runs[0].fit.passed == sr.runs[0].fit.total());  // the language on the shape it is written for
    for (const auto& st : sr.steps) CHECK(st.title.size() <= 33 * 3);
    dn::DiagramRequest rq;
    rq.steps = sr.steps;
    rq.style = &fm::formSheetStyle();
    rq.metersPerUnit = 0.001;
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    CHECK(sheet.tiles.size() == 4);
    const auto overl = fm::labelOverlaps(sheet);
    for (const auto& o : overl) std::printf("  overlap: %s\n", o.c_str());
    CHECK(overl.empty());
    // Eight with long names and Chinese: still no overlap.
    CHECK(fm::formSheet(*box, {"restrained-industrial", "consumer-unibody", "scifi-panelling", "brutalist-hard-surface", "automotive-surface", "hadid-objects",
                               "organic-essentialism", "ergonomic-sport"},
                        0.001, sr, why, testing::loadScaled(6), testing::loadScaled(12), 0));
    rq.steps = sr.steps;
    const dn::DiagramSheet eight = dn::buildDiagram(rq);
    CHECK(eight.tiles.size() == sr.steps.size() && sr.steps.size() >= 7);
    CHECK(fm::labelOverlaps(eight).empty());
    // A language that does not read is a note, not a tile; nine are refused.
    CHECK(fm::formSheet(*box, {"no-such-language", "dieter-rams"}, 0.001, sr, why) && sr.steps.size() == 1 && sr.notes.size() == 1);
    CHECK(!fm::formSheet(*box, std::vector<std::string>(9, "dieter-rams"), 0.001, sr, why) && has(why, "at most 8"));
}

TEST(form61d_reverse_from_a_picture)
{
    // A lying body 3:1 on the picture, corners rounded 30 px on top and 12 px below (two tiers), two holes through,
    // one dark split line across: a product-like picture of our own.
    Pic p(700, 340);
    const int rad[4] = {30, 30, 12, 12};
    p.roundRect(50, 80, 650, 280, rad, 205);
    p.disc(250, 180, 30, 255);
    p.disc(450, 180, 30, 255);
    p.hline(120, 580, 240, 90, 3);
    rv::Options o;
    o.file = "ours.png";
    rv::Read r = rv::readImage(p.r, o);
    if (std::getenv("FORM_TRACE"))
        for (const auto& c : r.could) std::printf("  read: %s\n", c.c_str());
    CHECK(r.ok && r.width == 601 && r.height == 201);
    CHECK(r.holes == 2 && !r.upright && r.mirror);
    CHECK(r.base == "box");
    CHECK(r.corners[0].kind == "round" && r.corners[2].kind == "round");
    CHECK(r.filletTiers == 2 && r.tierSizes.size() == 2 && r.tierSizes[0] > r.tierSizes[1]);
    CHECK(!r.tierSizes.empty() && std::fabs(r.tierSizes[0] - 30.0 / 201) < 0.04);
    CHECK(r.seams.size() == 1 && r.seams.front().horizontal && r.seamDensity == "sparse");
    CHECK(r.depthFrom == "GUESS");
    bool saidGuess = false, saidCamera = false;
    for (const auto& c : r.couldNot) saidGuess = saidGuess || has(c, "third side"), saidCamera = saidCamera || has(c, "facing the camera");
    CHECK(saidGuess && saidCamera);
    CHECK(r.order.size() == 3 && r.order[0].rfind("relations:", 0) == 0 && r.order[1].rfind("masses:", 0) == 0 && r.order[2].rfind("details:", 0) == 0);
    rv::Result res;
    std::string why;
    CHECK(rv::languageFromRead(r, o, res, why));
    CHECK(res.nearest.size() == 3 && res.style.str("parent") == res.nearest[0].first);
    CHECK(fs::forms().validate(res.style).empty());
    Json ops;
    CHECK(fm::opsOf(res.style, Json::object(), ops, why));
    std::vector<std::string> names;
    for (const Json& x : ops.items) names.push_back(x.str("op"));
    CHECK(names.front() == "proportion" && std::count(names.begin(), names.end(), "fillet") == 2 && std::count(names.begin(), names.end(), "hole") == 1 &&
          names.back() == "groove");
    // Scoring 61D: the top corners' size on the top rim (biggest first), the foot's below; the level line across z,
    // counted from the foot (the picture's line is 0.8 down from the top: 0.2 up).
    const Json* g = &ops.items.back();
    CHECK(g->str("axis") == "z" && std::fabs(g->num("at") - 0.2) < 0.03);
    std::vector<const Json*> fil;
    for (const Json& x : ops.items)
        if (x.str("op") == "fillet") fil.push_back(&x);
    CHECK(fil.size() == 2 && fil[0]->str("on") == "top" && fil[1]->str("on") == "bottom" && fil[0]->num("size") > fil[1]->num("size"));
    CHECK(fs::text(res.style, "about", "summary_zh").rfind("看图反推", 0) == 0 && res.style.get("about")->get("works")->items.empty());
    CHECK(res.board.get("frames")->items.size() == 4 && res.board.get("lines")->items.size() >= 4);  // outline, 2 holes, the line
    CHECK(has(res.text, "NOT read") && has(res.text, "relations -> masses -> details -> commands"));
    // It runs on a box, as any language.
    Json whole;
    CHECK(fs::forms().resolve(dn::json::write(res.style), whole, why));
    const fm::LanguageRun run = fm::runLanguage(*fm::testShape("box"), dn::json::write(res.style), 0.001, testing::loadScaled(12), testing::loadScaled(30));
    CHECK(run.ok && run.done >= 3);
    // The third side from a second view, and the AI's own readings over the picture's.
    Pic side(400, 340);
    const int r0[4] = {12, 12, 12, 12};
    side.roundRect(100, 80, 200, 280, r0, 205);  // 101 wide at the same 201 height
    o.side = side.r;
    r = rv::readImage(p.r, o);
    CHECK(r.depthFrom == "second view" && std::fabs(r.proportion[0] - 601.0 / 101) < 0.05 && std::fabs(r.proportion[1] - 201.0 / 101) < 0.05);
    o.read = J(R"({"proportion": [4, 2, 1], "fillet_tiers": 3, "seams": 2})");
    r = rv::readImage(p.r, o);
    CHECK(std::fabs(r.proportion[0] - 4) < 1e-9 && r.filletTiers == 3 && r.seams.size() == 2 && r.given.size() == 3);
    // A tapering upright body: a taper and standing up read.
    Pic t(400, 600);
    for (int y = 60; y <= 560; ++y) {
        const double half = 40 + 60.0 * (y - 60) / 500.0;
        for (int x = int(200 - half); x <= int(200 + half); ++x) t.px(x, y, 180);
    }
    rv::Options o2;
    r = rv::readImage(t.r, o2);
    CHECK(r.ok && r.upright && r.endTaper < 0.75 && r.taperAtStart);
    CHECK(rv::languageFromRead(r, o2, res, why));
    bool taper = false, stand = false;
    for (const Json& x : res.style.get("sequence")->get("ops")->items) taper = taper || x.str("op") == "taper", stand = stand || x.str("op") == "stand";
    CHECK(taper && stand);
    // Nothing on the picture: said.
    Pic blank(100, 100);
    r = rv::readImage(blank.r, o2);
    CHECK(!r.ok && has(r.why, "plain background"));
}

TEST(form61d_mass_in_a_sculpture_language)
{
    namespace ai = dn::arch::intent;
    dn::Document doc;
    // The card's phrase: Serra's plates made a pavilion (one object, the language's steps, style_fit).
    ai::Answer a = ai::run(doc, "mass", J(R"({"say": "塞拉的板做成一个展亭"})"));
    CHECK(a.ok() && a.made.size() == 1);
    std::string all;
    for (const auto& l : a.lines) all += l + "\n";
    CHECK(has(all, "form language steel-band") && has(all, "pavilion") && has(all, "style_fit"));
    if (!a.made.empty()) {
        const dn::Object* o = doc.find(a.made[0]);
        CHECK(o && o->name.rfind("Pavilion / ", 0) == 0);
        ON_BoundingBox b;
        o->geometry->GetBoundingBox(b, false);
        CHECK(b.Diagonal().z > 2000 && b.Diagonal().z < 6000 && b.Diagonal().x > 5000);  // pavilion scale, in millimetres
    }
    // form_style= with a size; English words.
    a = ai::run(doc, "mass", J(R"({"form_style": "henry-moore", "size": [6000, 3000, 2500]})"));
    CHECK(a.ok() && a.made.size() == 1);
    a = ai::run(doc, "mass", J(R"({"say": "a pavilion of Serra's steel bands"})"));
    CHECK(a.ok() && a.made.size() == 1);
    // Asked back: a sculpture without a manner; a name the library lacks; a twist and a language together.
    a = ai::run(doc, "mass", J(R"({"say": "做一个雕塑一样的展亭"})"));
    CHECK(!a.ok() && a.error.rfind("ask:", 0) == 0 && has(a.error, "form_style=\"henry-moore\""));
    a = ai::run(doc, "mass", J(R"({"say": "参考鲁道夫斯坦纳的手法做一个展亭"})"));
    CHECK(!a.ok() && a.error.rfind("ask:", 0) == 0 && has(a.error, "write_style kind=form"));
    a = ai::run(doc, "mass", J(R"({"say": "a pavilion of Serra's steel bands twisted 30 degrees"})"));
    CHECK(!a.ok() && a.error.rfind("ask:", 0) == 0 && has(a.error, "form_style=\"steel-band\"") && has(a.error, "ops="));
    // Batch 59's own phrases are 59's as before.
    doc.setSelection({});  // the pavilion made last is selected: 59's mass would take it as its footprint
    const size_t before = doc.objects().size();
    a = ai::run(doc, "mass", J(R"({"say": "a tower twisted 30 degrees, 40 x 40 m, 120 m tall"})"));
    if (!a.ok()) std::printf("  59 tower: %s\n", a.error.c_str());
    CHECK(a.ok() && doc.objects().size() > before);
    std::string lines;
    for (const auto& l : a.lines) lines += l + "\n";
    CHECK(!has(lines, "form language") && has(lines, "MassForm"));
    a = ai::run(doc, "mass", J(R"({"say": "盖里那样的一簇体块", "size": [30000, 20000], "height": 20000})"));
    lines.clear();
    for (const auto& l : a.lines) lines += l + "\n";
    CHECK(a.ok() && !has(lines, "form language"));
}

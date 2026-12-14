// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58A (docs/commands/batch58_plan.md): the leftovers of batch 46 marked C->58 and the new ones from CAGEFIX,
// NODEGAP2, FORMFIX and PROV. One test (or a few) per fix; the doc marks each item 〔58A done〕 or why not.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "core/BaseSurface.h"
#include "core/Command.h"
#include "core/CommandGuides.h"
#include "core/Diagram.h"
#include "core/DiagramViews.h"
#include "core/ModelingGuide.h"
#include "core/PatternLibrary.h"
#include "core/PatternLibraryParts.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/Tracery.h"
#include "core/TraceryArches.h"
#include "core/TraceryDrag.h"
#include "testing.h"

#include "opennurbs.h"

namespace {

// A plain 10 x 6 x 8 box standing on the ground, as a diagram's one step.
dn::DiagramRequest boxRequest()
{
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 6, 0), ON_3dPoint(0, 6, 0),
                             ON_3dPoint(0, 0, 8), ON_3dPoint(10, 0, 8), ON_3dPoint(10, 6, 8), ON_3dPoint(0, 6, 8)};
    std::shared_ptr<ON_Brep> b(ON_BrepBox(c));
    dn::DiagramRequest rq;
    dn::DiagramStep st;
    st.title = "MASS  体量";
    st.caption = "A box.";
    dn::DiagramObject o;
    o.geometry = b;
    o.id = 1;
    st.objects.push_back(o);
    rq.steps.push_back(st);
    return rq;
}

struct HiddenCount {
    int items = 0, dashed = 0;
};
HiddenCount hiddenOf(const dn::DiagramSheet& s)
{
    HiddenCount h;
    for (const auto& t : s.tiles)
        for (const auto& it : t.items)
            if (it.layer == "hidden") ++h.items, h.dashed += !it.dash.empty();
    return h;
}

}  // namespace

// batch46 L06: diagram op=draw drew the masses' hidden edges as dark dashes by default, which the user's grammar reads
// as the step before. The style op=draw draws with now leaves them out by default (MCP: hidden=none), draws them very
// light grey and solid (hidden=light, the storyboard's default) or as the style does (hidden=style).
TEST(c58a_diagram_hidden_edges_default)
{
    const dn::DiagramStyle& base = dn::diagramStyle();
    auto with = [&](const char* hidden) {
        dn::DiagramRequest rq = boxRequest();
        rq.style = &dn::dviews::styleWithHidden(base, hidden);
        const dn::DiagramSheet s = dn::buildDiagram(rq);
        const dn::DiagramCheck c = dn::checkDiagram(s, &rq);
        std::printf("  hidden=%s: %d hidden item(s), %d dashed, checks %s\n", hidden, hiddenOf(s).items, hiddenOf(s).dashed, c.ok() ? "ok" : "not ok");
        CHECK(c.hiddenEdgesPresent);  // "none" switches the rule off with the edges; "light" still draws them
        return hiddenOf(s);
    };
    const HiddenCount none = with("none"), light = with("light"), style = with("style");
    CHECK(none.items == 0);
    CHECK(light.items > 0 && light.dashed == 0);
    CHECK(style.items > 0 && style.dashed == style.items);
    // light: the style's "line" grey, thin
    const dn::DiagramStyle& l = dn::dviews::styleWithHidden(base, "light");
    CHECK(l.line("hidden").dash.empty() && l.line("hidden").width < base.line("outline").width * 0.5);
    CHECK(&dn::dviews::styleWithHidden(base, "style") == &base);
    CHECK(&dn::dviews::styleWithHidden(base, "light") == &l);  // kept: sheets point at it
}

// CAGEFIX's leftover: a smooth round end rolling in over three rows has its poles on the end ring, the faces round them
// turning about 22 degrees (under check base_surface's 35); the check now also reads the turn over two rings (60 degrees
// within 40 % of the body's size) as a corner. A ball's poles (a box's net pushed onto a sphere) stay mid-panel.
TEST(c58a_pole_on_end_ring_not_mid_panel)
{
    auto midPanel = [](const ON_SubD& sd, int* poles = nullptr) {
        const auto rep = dn::analyzeBaseSurface(sd, dn::BaseSurfaceLimits{});
        int mid = 0;
        for (const auto& p : rep.poles) mid += !p.corner;
        if (poles) *poles = int(rep.poles.size());
        return mid;
    };
    // the tube of test_cagefix's known case: 24 points round, radius 150, 0..600, three cap rows
    std::string table;
    for (double z : {0.0, 150.0, 300.0, 450.0, 600.0}) {
        if (!table.empty()) table += "/";
        for (int j = 0; j < 24; ++j) {
            const double a = 2 * ON_PI * j / 24;
            char b[64];
            std::snprintf(b, sizeof b, "%s%.4f,%.4f,%.1f", j ? ";" : "", 150 * std::cos(a), 150 * std::sin(a), z);
            table += b;
        }
    }
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::parseCageWords("Axis=Z Closed=Yes Cap=Both Bulge=60 Round=80 CapRows=3 Table=" + table, spec, why));
    const dn::CageResult r = dn::sectionCage(spec);
    CHECK(r.why.empty() && r.subd);
    if (r.subd) {
        int poles = 0;
        const int mid = midPanel(*r.subd, &poles);
        std::printf("  tube, 3 cap rows: %d poles, %d mid-panel\n", poles, mid);
        CHECK(poles == 8 && mid == 0);
    }
    // balls: a box net 6 and 8 a side pushed onto a sphere of radius 100
    for (unsigned n : {6u, 8u}) {
        const ON_3dPoint c[8] = {ON_3dPoint(-1, -1, -1), ON_3dPoint(1, -1, -1), ON_3dPoint(1, 1, -1), ON_3dPoint(-1, 1, -1),
                                 ON_3dPoint(-1, -1, 1), ON_3dPoint(1, -1, 1), ON_3dPoint(1, 1, 1),  ON_3dPoint(-1, 1, 1)};
        std::unique_ptr<ON_SubD> box(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, n, n, n, nullptr));
        CHECK(box != nullptr);
        if (!box) continue;
        auto pts = dn::subdControlPoints(*box);
        for (auto& p : pts) p = ON_3dPoint(ON_3dVector(p).UnitVector() * 100.0);
        const auto ball = dn::subdWithControlPoints(*box, pts);
        CHECK(ball != nullptr);
        if (!ball) continue;
        int poles = 0;
        const int mid = midPanel(*ball, &poles);
        std::printf("  ball, %u a side: %d poles, %d mid-panel\n", n, poles, mid);
        CHECK(poles == 8 && mid == 8);
    }
}

// CAGEFIX's leftover: Fit=Limit fits the soft parts only (a little worse than a hand fit that also set the points between
// the fixed columns); SectionCage's guide says when to use which.
TEST(c58a_fit_limit_when_to_use)
{
    const dn::CommandGuide* g = dn::findCommandGuide("SectionCage");
    CHECK(g != nullptr);
    if (!g) return;
    const std::string all = g->what + " " + g->notes;
    CHECK(all.find("When to use it (card 58A)") != std::string::npos);
    CHECK(all.find("leave it off for a quick shape from rough sections") != std::string::npos);
}

// batch46 L09 (47B): a drag handle's words named the internal step ("c_p2's x,y"). Now: "where construction point P2 is
// (x, y)", and plain points "where point P is (x, y)".
TEST(c58a_drag_handle_words)
{
    using namespace dn::tracery;
    std::string why;
    auto g = fromText("c_o = point 0 0\n"
                      "c_r = number 50\n"
                      "K = circle c_o c_r\n"
                      "c_p2 = point 50 0\n"
                      "Q = point 0 50\n"
                      "a: arc K from c_p2 to Q ccw\n",
                      "t", &why);
    CHECK(g.has_value());
    if (!g) {
        std::printf("  %s\n", why.c_str());
        return;
    }
    const Evaluation e = evaluate(*g);
    bool sawConstruction = false, sawPlain = false;
    for (const Handle& h : handlesFor(*g, e, "a")) {
        std::printf("  %s: %s%s%s\n", h.id.c_str(), h.holds.c_str(), h.why.empty() ? "" : " / ", h.why.c_str());
        CHECK(h.holds.find("c_") == std::string::npos && h.why.find("c_p2") == std::string::npos);
        sawConstruction |= h.holds == "where construction point P2 is (x, y)";
        sawPlain |= h.holds == "where point Q is (x, y)";
    }
    CHECK(sawConstruction && sawPlain);
}

// batch46 L11 (48A): at Ratio 0.5 the volute's inner turns crowded together; 0.6-0.7 reads classical. The default is
// 0.65 now (the command, dn.tracery.volute and the spec), and still a valid volute at the command's own sizes.
TEST(c58a_volute_default_ratio)
{
    using namespace dn::tracery;
    VoluteSpec s;
    CHECK(std::fabs(s.ratio - 0.65) < 1e-12);
    s.radius = 80, s.eye = 10;  // the Volute command's defaults
    std::string why;
    auto g = voluteGraph(s, "v", &why);
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    CHECK(e.ok());
    // the third turn's step is the ratio squared of the first's: 0.42 (0.25 at 0.5)
    std::vector<double> r;
    for (int i = 0; i < 12; ++i)
        if (const ProductResult* pr = e.product("v" + std::to_string(i)); pr && !pr->curves.empty()) r.push_back(pr->curves.front().r);
    CHECK(r.size() == 12);
    if (r.size() == 12) {
        const double first = r[0] - r[1], third = r[8] - r[9];
        std::printf("  volute 0.65: radii %.1f .. %.1f, third turn's step %.2f of the first's\n", r.front(), r.back(), third / first);
        CHECK(std::fabs(third / first - 0.65 * 0.65) < 1e-9);
    }
}

// batch46 L12 (48C): cracked ice had too many triangles; real panes are mostly four- and five-sided. Each split now
// keeps, of a few cuts, the one leaving the fewest triangles.
TEST(c58a_ice_crack_few_triangles)
{
    namespace pl = dn::patterns;
    int tri = 0, all = 0, four5 = 0;
    for (int seed = 1; seed <= 5; ++seed) {
        pl::PatternSettings s;
        s.cell = 10, s.width = 120, s.height = 90, s.seed = seed;
        for (int c : pl::parts::iceCrackCorners(s, s.width, s.height)) ++all, tri += c == 3, four5 += c == 4 || c == 5;
        CHECK(pl::makePattern("ice_crack", s).ok());
    }
    std::printf("  ice crack: %d panes, %.0f %% triangles, %.0f %% four or five sides\n", all, 100.0 * tri / all, 100.0 * four5 / all);
    CHECK(all > 400);
    CHECK(tri < 0.1 * all);
    CHECK(four5 > 0.7 * all);
}

// batch46 L75 (64A): ReadMusic's (and ImportOSM's) file dialog offered its files as "Node graphs".
TEST(c58a_file_dialog_filter)
{
    using C = dn::CommandContext;
    CHECK(C::fileIsNodeGraph(".dnnodes") && C::fileIsNodeGraph(".sftool"));
    CHECK(!C::fileIsNodeGraph(".mid *.midi *.musicxml *.xml *.mxl") && !C::fileIsNodeGraph(".osm"));
    CHECK(C::fileOpenPattern(".mid *.midi *.musicxml *.xml *.mxl") == "*.mid *.midi *.musicxml *.xml *.mxl");
}

// batch46 L62 (71A): guide examples write their files to /tmp (so they run on their own); each such guide now says to
// write where the user asks.
TEST(c58a_guide_tmp_examples_said)
{
    int n = 0;
    for (const dn::CommandGuide& g : dn::commandGuides()) {
        bool tmp = g.example.find("/tmp/") != std::string::npos;
        for (const auto& s : g.setup) tmp = tmp || s.find("/tmp/") != std::string::npos;
        if (!tmp) continue;
        ++n;
        if (g.notes.find("never /tmp for the user's work") == std::string::npos) std::printf("  %s: not said\n", g.name.c_str());
        CHECK(g.notes.find("never /tmp for the user's work") != std::string::npos);
    }
    CHECK(n >= 9);
}

// batch46 L81, L86 (61E, 65A): the form language and architecture style previews (one picture each) all read "01".
// Their styles no longer draw the tile number; a sheet of several still does.
TEST(c58a_lone_preview_no_number)
{
    auto numbers = [](const dn::DiagramSheet& s) {
        int n = 0;
        for (const auto& t : s.tiles)
            for (const auto& it : t.items) n += it.kind == dn::DiagramItem::Kind::Text && it.text == t.number;
        return n;
    };
    dn::DiagramStyle lone = dn::diagramStyle();
    lone.drawNumber = false;
    dn::DiagramRequest rq = boxRequest();
    rq.style = &lone;
    const dn::DiagramSheet a = dn::buildDiagram(rq);
    CHECK(a.tiles.size() == 1 && a.tiles[0].number == "01" && numbers(a) == 0);
    rq.style = nullptr;
    CHECK(numbers(dn::buildDiagram(rq)) == 1);
}

// batch46 L04 (45th batch's tasks): get_guide had no topic on diagrams. Now "diagrams" (the grammar, steps, groups,
// hidden edges, checks), and listed.
TEST(c58a_guide_topic_diagrams)
{
    const auto* t = dn::findGuideTopic("diagrams");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    for (const char* w : {"black dashes = the step before", "op=sequence", "op=step_done", "source=groups", "hidden=light", "kind=exploded"})
        CHECK(text.find(w) != std::string::npos);
    CHECK(dn::guideTopicList().find("- diagrams: ") != std::string::npos);
}

// CAGEFIX's leftover: a spiral ridge made a 10-wide tight pair (:tight=5) does not read in shading. The ways that do are
// there: a wider pair (:tight=R, the pair's gap grows with R) or a true crease (NAME@pJ alone); both build on a
// twisting closed column, and SectionCage's guide says which to use.
TEST(c58a_spiral_ridge_wide_pair_or_crease)
{
    // a 16-point rounded square section, 200 across, turning 6 degrees a station over 11 stations 150 apart
    auto table = [] {
        std::string t;
        for (int i = 0; i <= 10; ++i) {
            if (i) t += "/";
            const double tw = 6.0 * i * ON_PI / 180;
            for (int j = 0; j < 16; ++j) {
                const double a = 2 * ON_PI * j / 16, c = std::cos(a), s = std::sin(a);
                const double x = 100 * (c < 0 ? -1 : 1) * std::pow(std::abs(c), 0.5), y = 100 * (s < 0 ? -1 : 1) * std::pow(std::abs(s), 0.5);
                char b[64];
                std::snprintf(b, sizeof b, "%s%.4f,%.4f,%.1f", j ? ";" : "", x * std::cos(tw) - y * std::sin(tw), x * std::sin(tw) + y * std::cos(tw), 150.0 * i);
                t += b;
            }
        }
        return t;
    }();
    auto gapAtMiddle = [](const dn::CageResult& r) {
        // the ridge point at z 750 (point 2, the rounded square's corner) and its nearest neighbour on the same station
        const double a = 2 * ON_PI * 2 / 16, tw = 30.0 * ON_PI / 180;
        const double x = 100 * std::pow(std::cos(a), 0.5), y = 100 * std::pow(std::sin(a), 0.5);
        const ON_3dPoint want(x * std::cos(tw) - y * std::sin(tw), x * std::sin(tw) + y * std::cos(tw), 750);
        int at = -1;
        for (size_t i = 0; i < r.net.pts.size(); ++i)
            if (at < 0 || r.net.pts[i].DistanceTo(want) < r.net.pts[size_t(at)].DistanceTo(want)) at = int(i);
        double gap = 1e300;
        for (size_t i = 0; i < r.net.pts.size(); ++i)
            if (int(i) != at && std::abs(r.net.pts[i].z - 750) < 1e-6) gap = std::min(gap, r.net.pts[i].DistanceTo(r.net.pts[size_t(at)]));
        return gap;
    };
    double gaps[2] = {0, 0};
    int k = 0;
    for (const char* ridge : {"ridge@p2:tight=5", "ridge@p2:tight=30"}) {
        dn::CageSpec spec;
        std::string why;
        CHECK(dn::parseCageWords(std::string("Axis=Z Closed=Yes Cap=Both Round=0 Crease=") + ridge + " Table=" + table, spec, why));
        const dn::CageResult r = dn::sectionCage(spec);
        CHECK(r.why.empty() && r.subd && r.closed);
        gaps[k++] = r.subd ? gapAtMiddle(r) : 0;
    }
    std::printf("  tight pair gap at the middle: tight=5 %.1f, tight=30 %.1f\n", gaps[0], gaps[1]);
    CHECK(gaps[1] > 3 * gaps[0]);
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::parseCageWords("Axis=Z Closed=Yes Cap=Both Round=0 Crease=ridge@p2 Table=" + table, spec, why));
    const dn::CageResult r = dn::sectionCage(spec);
    CHECK(r.why.empty() && r.subd && r.closed);
    std::printf("  true crease: %zu creased edges\n", r.net.creases.size());
    CHECK(r.net.creases.size() >= 10);
    const dn::CommandGuide* g = dn::findCommandGuide("SectionCage");
    CHECK(g && g->notes.find("A ridge that must read in shading") != std::string::npos);
}

// Found while shooting the tutorial: the Cut toolbar tab read 剪切 (the clipboard's Cut) and DrawCut's prompts were
// English in the Chinese interface. The tab has its own entry ("toolbar tab", read by qtrTab), and every DrawCut prompt
// is wrapped in tr() with a translation in the .ts.
TEST(c58a_cut_tab_and_drawcut_prompts_translated)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/translations/dnurbs_zh_CN.ts", std::ios::binary);
    const std::string ts((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(ts.find("<source>Cut</source>\n        <comment>toolbar tab</comment>\n        <translation>切削</translation>") != std::string::npos);
    std::ifstream c(std::string(DNURBS_SOURCE_DIR) + "/src/core/commands/DrawCutCommands.cpp", std::ios::binary);
    const std::string src((std::istreambuf_iterator<char>(c)), std::istreambuf_iterator<char>());
    int prompts = 0, wrapped = 0, translated = 0;
    for (size_t at = src.find("p.text = "); at != std::string::npos; at = src.find("p.text = ", at + 1)) {
        ++prompts;
        size_t end = at;  // the statement's ';' outside the string literals
        for (bool inText = false; end < src.size() && (inText || src[end] != ';'); ++end)
            if (src[end] == '"' && src[end - 1] != '\\') inText = !inText;
        const std::string stmt = src.substr(at, end - at);
        if (stmt.find("tr(\"") == std::string::npos) continue;
        ++wrapped;
        // each tr("...") literal (joined across lines) has a <source> in the .ts
        bool all = true;
        for (size_t q = stmt.find("tr(\""); q != std::string::npos; q = stmt.find("tr(\"", q + 1)) {
            std::string text;
            size_t i = q + 3;
            while (i < stmt.size() && stmt[i] == '"') {
                const size_t close = stmt.find('"', i + 1);
                text += stmt.substr(i + 1, close - i - 1);
                i = stmt.find_first_not_of(" \n", close + 1);
                if (i == std::string::npos) break;
            }
            std::string esc;
            for (char ch : text) esc += ch == '\'' ? std::string("&apos;") : std::string(1, ch);
            if (ts.find("<source>" + text + "</source>") == std::string::npos && ts.find("<source>" + esc + "</source>") == std::string::npos) {
                std::printf("  not in the .ts: %s\n", text.c_str());
                all = false;
            }
        }
        translated += all;
    }
    std::printf("  DrawCut prompts: %d, wrapped in tr %d, all translated %d\n", prompts, wrapped, translated);
    CHECK(prompts >= 18 && wrapped == prompts && translated == prompts);
}

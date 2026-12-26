// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64D (docs/commands/batch64_music_space.md, "64D 给 AI 和分步图"): card 64B's analysis feeding card 64C's mapping in
// a graph as it is (music.motifs -> music.map_motif, music.form -> music.map_form) on BWV 846 bars 1-4 and on a hand-made
// ABA piece; the structure summary's lines for planning space; the four-step sheet score -> rhythm -> grid -> mass
// (core/MusicDiagram.h) in the diagram grammar; the guide topic music_space. Every score is written by hand (BWV 846 from
// its public-domain notes in tests/music_scores_by_hand.h); nothing downloaded.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/FormSheet.h"
#include "core/ModelingGuide.h"
#include "core/Music.h"
#include "core/MusicAnalysis.h"
#include "core/MusicDiagram.h"
#include "core/MusicMap.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "music_scores_by_hand.h"
#include "opennurbs.h"
#include "testing.h"

using namespace dn::nodes;
namespace mm = dn::music::map;

namespace {

namespace fs = std::filesystem;

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }
bool has(const std::string& text, const std::string& what)
{
    const bool ok = text.find(what) != std::string::npos;
    if (!ok) std::printf("    missing: %s\n", what.c_str());
    return ok;
}

fs::path scratch(const char* name)
{
    const fs::path d = fs::temp_directory_path() / "dnurbs_music_64d";
    fs::create_directories(d);
    return d / name;
}

// ---- a hand-made ABA piece (4/4, divisions 4: a quarter is 4) -------------------------------------------------------
// A (bars 1-4): a theme C4 q D4 e E4 e C4 q G4 q, the theme a fifth up, a held C5 and a rest, a closing C4 E4 G4.
// B (bars 5-8): the theme inverted (from C5), the theme augmented twice over two bars, a bar's rest.
// A again (bars 9-12), as bars 1-4.
std::string pitchXml(int midi)
{
    static const char* const names[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
    static const int alters[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    std::string s = "<pitch><step>" + std::string(names[midi % 12]) + "</step>";
    if (alters[midi % 12]) s += "<alter>1</alter>";
    return s + "<octave>" + std::to_string(midi / 12 - 1) + "</octave></pitch>";
}

std::string abaXml()
{
    using Bar = std::vector<std::pair<int, int>>;  // (pitch or -1 a rest, duration in sixteenths)
    const std::vector<Bar> a = {{{60, 4}, {62, 2}, {64, 2}, {60, 4}, {67, 4}},
                                {{67, 4}, {69, 2}, {71, 2}, {67, 4}, {74, 4}},
                                {{72, 8}, {-1, 8}},
                                {{60, 4}, {64, 4}, {67, 4}, {-1, 4}}};
    const std::vector<Bar> b = {{{72, 4}, {70, 2}, {68, 2}, {72, 4}, {65, 4}},
                                {{60, 8}, {62, 4}, {64, 4}},
                                {{60, 8}, {67, 8}},
                                {{-1, 16}}};
    std::vector<Bar> bars = a;
    bars.insert(bars.end(), b.begin(), b.end());
    bars.insert(bars.end(), a.begin(), a.end());
    std::string x = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Line</part-name></score-part></part-list><part id="P1">)";
    for (size_t m = 0; m < bars.size(); ++m) {
        x += "<measure number=\"" + std::to_string(m + 1) + "\">";
        if (m == 0) x += "<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>";
        for (const auto& [p, d] : bars[m]) {
            const std::string tail = "<duration>" + std::to_string(d) + "</duration><voice>1</voice></note>";
            x += p < 0 ? "<note><rest/>" + tail : "<note>" + pitchXml(p) + tail;
        }
        x += "</measure>";
    }
    return x + "</part></score-partwise>";
}

dn::music::Score scoreOf(const std::string& xml, const char* name)
{
    dn::music::Score s;
    std::string why;
    if (!dn::music::readMusicXml(xml, s, why)) std::printf("  not read: %s\n", why.c_str());
    s.name = name;
    return s;
}

// A small graph runner: nodes by name, values set, outputs read (as card 64C's test).
struct G {
    Graph g;
    std::map<std::string, NodeId> ids;
    dn::Document doc;
    EvalContext ctx;
    std::unique_ptr<Evaluator> ev;
    G() { ctx.model = &doc; }
    NodeId add(const std::string& name, const std::string& kind)
    {
        const NodeId id = g.add(kind);
        CHECK(id != 0);
        ids[name] = id;
        return id;
    }
    void set(const std::string& name, const char* port, const Value& v) { g.setValue(ids[name], port, Data{v}); }
    bool link(const std::string& a, const char* out, const std::string& b, const char* in) { return g.connect(ids[a], out, ids[b], in); }
    void run()
    {
        if (!ev) ev = std::make_unique<Evaluator>(g);
        ev->runAll(ctx);
    }
    std::string error(const std::string& name)
    {
        const NodeState* s = g.state(ids[name]);
        return s ? s->error : "no state";
    }
    const Data& out(const std::string& name, const char* port)
    {
        static const Data none;
        const NodeKind* k = g.kindOf(ids[name]);
        const NodeState* s = g.state(ids[name]);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", name.c_str(), s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    // A score read through Read Music (by File).
    void read(const std::string& name, const std::string& xml, const char* file)
    {
        const fs::path p = scratch(file);
        std::ofstream(p, std::ios::binary) << xml;
        add(name, "music.read");
        set(name, "File", Value::text(p.string()));
    }
};

ON_BoundingBox boxOf(const Value& v)
{
    ON_BoundingBox b;
    if (const auto* g = v.asGeometry(); g && *g) (*g)->GetTightBoundingBox(b);
    return b;
}

double detailNumber(const Value& v, const char* name)
{
    const auto a = attr::attributesOf(v);
    const attr::Column* c = a ? a->find(name) : nullptr;
    return c && c->size() ? c->numberAt(0) : -12345;
}

std::string detailText(const Value& v, const char* name)
{
    const auto a = attr::attributesOf(v);
    const attr::Column* c = a ? a->find(name) : nullptr;
    return c && c->type == attr::AType::Text && !c->txt.empty() ? c->txt[0] : std::string();
}

std::vector<ON_3dPoint> pointsOf(const Value& v)
{
    std::vector<ON_3dPoint> out;
    const auto* g = v.asGeometry();
    const auto* c = g && *g ? ON_PolylineCurve::Cast(attr::bareGeometry(*g).get()) : nullptr;
    for (int k = 0; c && k < c->PointCount(); ++k) out.push_back(c->m_pline[k]);
    return out;
}

// The motif graph: Read Music -> Motifs -> Motif Transforms (Shape: an asymmetric hook 0,0 -> 1,0 -> 1,0.5), a beat 1 long,
// a semitone 0.1 up. Checks every shape against its 64B statement: left edge at its start, mirrored for an inversion,
// reversed for a retrograde, scaled by its factor, raised by its transpose.
void motifGraphChecks(const std::string& xml, const char* file, int wantStatements)
{
    G t;
    t.read("r", xml, file);
    t.add("mo", "music.motifs");
    t.add("mm", "music.map_motif");
    CHECK(t.link("r", "Events", "mo", "Events") && t.link("r", "Bars", "mo", "Bars"));
    CHECK(t.link("mo", "Marks", "mm", "Occurrences"));
    ON_Polyline hook;
    hook.Append(ON_3dPoint(0, 0, 0));
    hook.Append(ON_3dPoint(1, 0, 0));
    hook.Append(ON_3dPoint(1, 0.5, 0));
    t.g.setValue(t.ids["mm"], "Shape", Data{Value::geometry(std::make_shared<ON_PolylineCurve>(hook))});
    t.set("mm", "Beat Length", Value::number(1));
    t.set("mm", "Pitch Step", Value::number(0.1));
    t.set("mm", "Motif", Value::integer(1));
    t.run();
    CHECK(t.error("mo").empty() && t.error("mm").empty());
    const Data& marks = t.out("mo", "Marks");
    const Data& shapes = t.out("mm", "Shapes");
    int m1 = 0;
    for (const Value& mk : marks) m1 += detailNumber(mk, "motif") == 1;
    std::printf("  %s: %zu marks (%d of motif 1), %zu shapes\n", file, marks.size(), m1, shapes.size());
    CHECK(m1 == wantStatements && int(shapes.size()) == m1);
    for (size_t i = 0; i < shapes.size() && i < marks.size(); ++i) {
        const Value& mk = marks[i];
        const std::string rel = detailText(mk, "relation");
        const double start = detailNumber(mk, "start"), scale = detailNumber(mk, "scale"), tp = detailNumber(mk, "transpose");
        const auto p = pointsOf(shapes[i]);
        const ON_BoundingBox b = boxOf(shapes[i]);
        std::printf("    %zu: %-34s start %-5g length %-5g factor %-4g transpose %-3g -> x %g..%g y %g..%g\n", i + 1, rel.c_str(), start,
                    detailNumber(mk, "length"), scale, tp, b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y);
        CHECK(detailText(shapes[i], "relation") == rel);  // the shape keeps 64B's own name
        CHECK(near(b.m_min.x, start, 1e-6));              // its left edge at its start (a beat 1)
        CHECK(near(b.m_max.x - b.m_min.x, scale, 1e-6));  // as wide as its factor (the base is 1 wide)
        const bool inv = rel.find("inversion") != std::string::npos, retro = rel.find("retrograde") != std::string::npos;
        if (p.size() == 3) {
            // The hook's corner (1, 0.5 end) moves: retrograde puts the riser on the left, inversion turns it downwards.
            const ON_3dPoint riserTop = p[2], riserFoot = p[1];
            CHECK(near(riserTop.x, retro ? b.m_min.x : b.m_max.x));
            CHECK(inv ? riserTop.y < riserFoot.y : riserTop.y > riserFoot.y);
            // Raised by the transpose: the foot line's height from the base's middle (0.25) moved by transpose x 0.1.
            const double mid = 0.5 * (b.m_min.y + b.m_max.y);
            CHECK(near(mid, 0.25 + 0.1 * tp, 1e-6));
        }
    }
}

// The form graph: Read Music -> Form -> Form to Sequence (Form's Sections carry each section's intensity; Events too).
struct FormRun {
    std::vector<std::string> labels, roles;
    std::vector<ON_BoundingBox> zones;
};
FormRun formGraph(const std::string& xml, const char* file)
{
    G t;
    t.read("r", xml, file);
    t.add("fo", "music.form");
    t.add("mf", "music.map_form");
    CHECK(t.link("r", "Events", "fo", "Events") && t.link("r", "Bars", "fo", "Bars"));
    CHECK(t.link("fo", "Sections", "mf", "Sections") && t.link("r", "Events", "mf", "Events"));
    t.set("mf", "Beat Length", Value::number(1000));
    t.set("mf", "Gap", Value::number(0));
    t.run();
    CHECK(t.error("fo").empty() && t.error("mf").empty());
    FormRun r;
    for (const Value& v : t.out("mf", "Labels")) r.labels.push_back(*v.asText());
    for (const Value& v : t.out("mf", "Roles")) r.roles.push_back(*v.asText());
    for (const Value& v : t.out("mf", "Zones")) r.zones.push_back(boxOf(v));
    CHECK(t.out("mf", "Masses").size() == r.zones.size());
    return r;
}

}  // namespace

// Card 64B's relation names read by card 64C: theme, repeat, transposition +n, the mirrors, scalings and variants.
TEST(music_64d_1_relation_names)
{
    const std::vector<std::pair<const char*, const char*>> cases = {
        {"theme", "theme"},
        {"repeat", "repeat"},
        {"transposition +7", "transposition"},
        {"retrograde inversion", "retrograde-inversion"},
        {"inversion, augmentation x2 at +7", "inversion+augmentation"},
        {"diminution x1/2", "diminution"},
        {"variant", "variant"},  // one word: as written; relationOps reads it as identity
        {"variant of the retrograde", "retrograde"},
        {"inversion+augmentation", "inversion+augmentation"},
    };
    for (const auto& [in, want] : cases) {
        const std::string got = mm::relationFromAnalysis(in);
        if (got != want) std::printf("    %s -> %s (want %s)\n", in, got.c_str(), want);
        CHECK(got == want);
        mm::MotifOps ops;
        std::string why;
        CHECK(mm::relationOps(in, ops, why));
    }
    mm::MotifOps ops;
    std::string why;
    CHECK(mm::relationOps("inversion, augmentation x2 at +7", ops, why) && ops.mirrorY && ops.scaled && !ops.smaller && !ops.mirrorX);
    CHECK(mm::relationOps("variant of the retrograde inversion", ops, why) && ops.mirrorX && ops.mirrorY && !ops.scaled);
    CHECK(!mm::relationOps("sideways, at +3", ops, why) && why.find("is not a motif relation") != std::string::npos);
}

// music.motifs -> music.map_motif with no conversion: BWV 846 bars 1-4 (the arpeggio, 8 statements) and the ABA piece (its
// theme, transposed, inverted, augmented, returning).
TEST(music_64d_2_motifs_feed_map_motif)
{
    motifGraphChecks(dn_test_music::bwv846Bars1to4(), "bwv846.musicxml", 8);
    const dn::music::Score aba = scoreOf(abaXml(), "aba");
    const auto motifs = dn::music::motifsOf(aba);
    CHECK(!motifs.empty());
    if (motifs.empty()) return;
    for (const auto& o : motifs[0].occurrences) std::printf("  aba bar %d: %s\n", o.bar, o.relation().c_str());
    // The theme, a fifth up, inverted, augmented twice, and both again in the return: six statements, all named.
    CHECK(motifs[0].occurrences.size() == 6);
    bool inv = false, aug = false, tr = false;
    for (const auto& o : motifs[0].occurrences) {
        const std::string r = o.relation();
        inv = inv || r.find("inversion") != std::string::npos;
        aug = aug || r.find("augmentation x2") != std::string::npos;
        tr = tr || r.find("transposition +7") != std::string::npos;
    }
    CHECK(inv && aug && tr);
    motifGraphChecks(abaXml(), "aba.musicxml", int(motifs[0].occurrences.size()));
    // The filter: a motif number that is not there is said plainly.
    G t;
    t.read("r", abaXml(), "aba2.musicxml");
    t.add("mo", "music.motifs");
    t.add("mm", "music.map_motif");
    CHECK(t.link("r", "Events", "mo", "Events") && t.link("r", "Bars", "mo", "Bars") && t.link("mo", "Marks", "mm", "Occurrences"));
    t.g.setValue(t.ids["mm"], "Shape", Data{Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)))});
    t.set("mm", "Motif", Value::integer(9));
    t.run();
    CHECK(t.error("mm").find("Motif 9") != std::string::npos);
    // Motif 0 (the default) takes every statement of every motif.
    t.set("mm", "Motif", Value::integer(0));
    t.run();
    CHECK(t.error("mm").empty() && t.out("mm", "Shapes").size() == t.out("mo", "Marks").size());
}

// music.form -> music.map_form with no conversion: the ABA piece as entrance, development, return (2026-12-23: its B is
// calmer than A, so it is no climax, and the zones are sized by intensity); BWV 846's one section as an
// entrance. The same sections as read_music op=form's JSON give the same zones.
TEST(music_64d_3_form_feeds_map_form)
{
    const FormRun aba = formGraph(abaXml(), "aba_form.musicxml");
    std::printf("  aba: %zu zones\n", aba.zones.size());
    CHECK(aba.labels == (std::vector<std::string>{"A", "B", "A"}));
    CHECK(aba.roles == (std::vector<std::string>{"entrance", "development", "return"}));
    // Each zone as long as its section (16 beats x 1000), in order along x, no gap.
    bool placed = aba.zones.size() == 3;
    for (size_t i = 0; i < aba.zones.size() && placed; ++i) placed = near(aba.zones[i].m_min.x, 16000.0 * double(i)) && near(aba.zones[i].m_max.x, 16000.0 * double(i + 1));
    CHECK(placed);
    // Sized by intensity (2026-12-23): the two A's the same width, the calmer B narrower.
    if (aba.zones.size() == 3) {
        const double wa = aba.zones[0].m_max.y - aba.zones[0].m_min.y, wb = aba.zones[1].m_max.y - aba.zones[1].m_min.y, wc = aba.zones[2].m_max.y - aba.zones[2].m_min.y;
        CHECK(near(wa, wc, 1e-6) && wb < wa - 1);
    }
    const FormRun bwv = formGraph(dn_test_music::bwv846Bars1to4(), "bwv846_form.musicxml");
    CHECK(bwv.labels == (std::vector<std::string>{"A"}) && bwv.roles == (std::vector<std::string>{"entrance"}));
    CHECK(bwv.zones.size() == 1 && near(bwv.zones[0].m_max.x - bwv.zones[0].m_min.x, 16000));
    // read_music op=form's JSON sections (start, end, length, role) go into Sections as text.
    const dn::music::Score s = scoreOf(abaXml(), "aba");
    const auto st = dn::music::analyse(s);
    std::string why;
    const auto j = dn::json::parse(dn::music::structureJson(s, st, "form"), &why);
    CHECK(j && j->get("form") && j->get("form")->get("sections"));
    if (!j || !j->get("form") || !j->get("form")->get("sections")) return;
    const std::string sections = dn::json::write(*j->get("form")->get("sections"));
    std::vector<mm::Section> parsed;
    CHECK(mm::parseSections(sections, parsed, why));
    CHECK(parsed.size() == 3 && parsed[1].role == "development" && parsed[1].intensity >= 0 && near(parsed[2].length, 16));
    CHECK(j->get("form")->str("sections_text") == "A 0 16; B 16 16; A 32 16");
    // And the JSON without length (start and end only) still reads.
    std::vector<mm::Section> old;
    CHECK(mm::parseSections(R"([{"label":"A","start":0,"end":16},{"label":"B","start":16,"end":32}])", old, why) && old.size() == 2 && near(old[1].length, 16));
}

// The summary gives an AI what it plans space from (relations -> masses -> details -> commands).
TEST(music_64d_4_summary_for_space)
{
    const dn::music::Score s = scoreOf(dn_test_music::bwv846Bars1to4(), "bwv846");
    const auto st = dn::music::analyse(s);
    const std::string t = dn::music::structureText(s, st);
    std::printf("%s", t.c_str());
    for (const char* w : {"time 4/4", "key C major", "4 bars, 64 notes", "Metre: 4/4 (simple quadruple)", "strong 0, medium 2", "Phrases: 1: bars 1-4 (end, cadence V7-I)",
                          "Motifs: 1 (a variant keeps the theme's contour and rhythm", "M1: 6 notes, rising broken chord (arpeggio)", "1 theme, 3 repeats, 4 variants",
                          "Intervals: melodic P4 4:3", "Density: even, 4 notes a beat in every bar (no peak)", "sections A (bars 1-4, beats 0-16)", "one section",
                          "bar 4 brings back bar 1", "Roles: A entrance (one section", "Space: sections \"A 0 16\"", "music.map_motif (Motif=1 for M1)",
                          "get_guide topic=music_space"})
        CHECK(has(t, w));
    std::string why;
    const auto j = dn::json::parse(dn::music::structureJson(s, st, "summary"), &why);
    CHECK(j && j->get("density") && j->get("density")->get("even") && j->get("density")->get("even")->b);
    const dn::music::Score aba = scoreOf(abaXml(), "aba");
    const auto sa = dn::music::analyse(aba);
    const std::string ta = dn::music::structureText(aba, sa);
    std::printf("%s", ta.c_str());
    CHECK(has(ta, "Roles: A entrance, B development, A return (no climax") && has(ta, "Space: sections \"A 0 16; B 16 16; A 32 16\"") && has(ta, "ternary (ABA)"));
    CHECK(has(ta, "Density: peak bar"));
    CHECK((dn::music::sectionRoles(aba, sa.form) == std::vector<std::string>{"entrance", "development", "return"}));
}

// The four-step sheet: four tiles in order, score -> rhythm -> grid -> mass, labels apart, the grammar's checks.
TEST(music_64d_5_four_step_sheet)
{
    for (const auto& [xml, name, bays] : std::vector<std::tuple<std::string, const char*, int>>{{dn_test_music::bwv846Bars1to4(), "bwv846", 16}, {abaXml(), "aba", 48}}) {
        const dn::music::Score s = scoreOf(xml, name);
        dn::music::SpaceSheet ss;
        std::string why;
        CHECK(dn::music::spaceSheet(s, ss, why));
        CHECK(ss.steps.size() == 4 && ss.methods.size() == 4 && ss.bays == bays);
        if (ss.steps.size() != 4) continue;
        const char* titles[4] = {"SCORE  乐谱", "RHYTHM  节奏", "GRID  网格", "MASS  体量"};
        for (int i = 0; i < 4; ++i) CHECK(ss.steps[size_t(i)].title == titles[i] && ss.steps[size_t(i)].number == i + 1);
        // What each tile holds: the notes; a post a big beat (16 in four bars of 4/4); a column pair a bay line; a block a bay.
        auto count = [&](int i, const std::string& role) {
            return int(std::count_if(ss.steps[size_t(i)].objects.begin(), ss.steps[size_t(i)].objects.end(), [&](const dn::DiagramObject& o) { return o.role == role; }));
        };
        CHECK(count(0, "") == s.noteCount() && count(0, "guide") == int(s.bars.size()) + 1);
        CHECK(count(1, "operated") == int(s.bars.size()) * 4 && count(1, "context") == s.noteCount());
        CHECK(count(2, "operated") == 2 * (bays + 1) && count(3, "operated") == bays);
        const dn::DiagramRequest rq = dn::music::spaceSheetRequest(ss);
        const dn::DiagramSheet sheet = dn::buildDiagram(rq);
        CHECK(sheet.tiles.size() == 4);
        bool order = sheet.tiles.size() == 4;
        for (size_t i = 0; i < sheet.tiles.size() && order; ++i) order = sheet.tiles[i].title == titles[i] && sheet.tiles[i].index == int(i);
        CHECK(order);
        // One row, left to right.
        for (size_t i = 1; i < sheet.tiles.size(); ++i) CHECK(sheet.tiles[i].x > sheet.tiles[i - 1].x && near(sheet.tiles[i].y, sheet.tiles[0].y));
        const auto overlaps = dn::form::labelOverlaps(sheet);
        for (const auto& o : overlaps) std::printf("  overlap: %s\n", o.c_str());
        CHECK(overlaps.empty());
        const dn::DiagramCheck c = dn::checkDiagram(sheet, &rq);
        for (const auto& p : c.problems) std::printf("  check: %s\n", p.c_str());
        CHECK(c.textBandClear && c.redOnlyOperated);
        for (const auto& tile : sheet.tiles) std::printf("  %s: %s (%zu items)\n", tile.title.c_str(), tile.caption.c_str(), tile.items.size());
        CHECK(sheet.tiles[3].caption.find(sheet.tiles.size() == 4 && std::string(name) == "aba" ? "A B A" : "A") != std::string::npos);
        const std::string svg = dn::diagramSvg(sheet);
        CHECK(svg.find("RHYTHM") != std::string::npos && svg.find("体量") != std::string::npos);
    }
    // A score with no notes is refused plainly.
    dn::music::Score empty;
    dn::music::SpaceSheet ss;
    std::string why;
    CHECK(!dn::music::spaceSheet(empty, ss, why) && !why.empty());
    // Kept in a document: by name, the only one, or the names when several.
    dn::Document doc;
    dn::music::Score kept;
    CHECK(!dn::music::keptScore(doc, "", kept, why) && why.find("no score") != std::string::npos);
    dn::music::keepScore(doc, scoreOf(abaXml(), "aba"), "keep");
    CHECK(dn::music::keptScore(doc, "", kept, why) && kept.name == "aba");
    dn::music::keepScore(doc, scoreOf(dn_test_music::bwv846Bars1to4(), "bwv846"), "keep");
    CHECK(!dn::music::keptScore(doc, "", kept, why) && why.find("aba") != std::string::npos && why.find("bwv846") != std::string::npos);
    CHECK(dn::music::keptScore(doc, "bwv846", kept, why) && kept.noteCount() == 64);
    CHECK(!dn::music::keptScore(doc, "nope", kept, why) && why.find("kept: ") != std::string::npos);
}

// The guide topic: findable as an AI writes it, the methods it names, its example (run by modeling_guide_2) well formed.
TEST(music_64d_6_guide_topic)
{
    const dn::GuideTopic* t = dn::findGuideTopic("music_space");
    CHECK(t != nullptr);
    if (!t) return;
    CHECK(dn::findGuideTopic("music space") == t && dn::findGuideTopic("Music-Space") == t);
    const std::string text = dn::guideTopicText(*t);
    for (const char* w : {"read_music op=summary", "Relations before masses", "music.map_bays", "music.map_solid_void", "music.map_density", "music.map_pitch",
                          "music.map_velocity", "music.map_voice", "music.map_motif", "music.map_form", "music.map_ratio", "music.map_time", "A facade",
                          "A plan sequence", "A pattern", "Motif=1", "diagram source=music", "op=sequence source=music", "Methods, not recipes"})
        CHECK(has(text, w));
    CHECK(dn::guideTopicList().find("- music_space: ") != std::string::npos);
    const auto examples = dn::guideTopicExamples(*t);
    CHECK(!examples.empty() && examples.front()->needs.empty());
}

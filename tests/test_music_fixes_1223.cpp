// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Music to form, 2026-12-23 (docs/commands/batch64_music_space.md, "2026-12-23 现状和修正"): what was measured as an AI
// client and fixed. The form read at the piece's own scale (returns that chance does not explain, no section under Min
// Bars), a return over a changed accompaniment, how intense each section is and a climax only where there is one, Form to
// Sequence sized by intensity, dynamic marks and hairpins as velocities, repeats played out, a wall with no margin.
// Every score here is written by hand or is one of examples/batch64 (BWV 846 from its public-domain notes); nothing
// downloaded.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/Music.h"
#include "core/MusicAnalysis.h"
#include "core/MusicMap.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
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

std::string exampleText(const char* name)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/examples/batch64/" + name, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

dn::music::Score scoreOf(const std::string& xml, const char* name, const dn::music::ReadOptions& options = {})
{
    dn::music::Score s;
    std::string why;
    if (!dn::music::readMusicXml(xml, s, why, options)) std::printf("  not read: %s\n", why.c_str());
    s.name = name;
    return s;
}

std::string labels(const dn::music::Form& f)
{
    std::string t;
    for (const auto& s : f.sections) t += (t.empty() ? "" : " ") + s.label + "(" + std::to_string(s.barFrom) + "-" + std::to_string(s.barTo) + ")";
    return t;
}

// ---- scores written by hand: one part, 4/4, a quarter note = 4; voices one after another with <backup> ---------------
using Notes = std::vector<std::pair<int, int>>;  // (MIDI pitch or -1 a rest, sixteenths)

std::string pitchXml(int midi)
{
    static const char* const names[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
    static const int alters[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    std::string s = "<pitch><step>" + std::string(names[midi % 12]) + "</step>";
    if (alters[midi % 12]) s += "<alter>1</alter>";
    return s + "<octave>" + std::to_string(midi / 12 - 1) + "</octave></pitch>";
}

// voices[v][m]: voice v+1's notes in measure m. first[m] is written before measure m's notes, last[m] after them.
std::string scoreXml(const std::vector<std::vector<Notes>>& voices, const std::map<int, std::string>& first = {}, const std::map<int, std::string>& last = {})
{
    std::string x = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Piano</part-name></score-part></part-list><part id="P1">)";
    const size_t bars = voices.empty() ? 0 : voices[0].size();
    for (size_t m = 0; m < bars; ++m) {
        x += "<measure number=\"" + std::to_string(m + 1) + "\">";
        if (m == 0) x += "<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>";
        if (auto it = first.find(int(m)); it != first.end()) x += it->second;
        for (size_t v = 0; v < voices.size(); ++v) {
            if (v) x += "<backup><duration>16</duration></backup>";
            for (const auto& [p, d] : voices[v][m]) {
                const std::string tail = "<duration>" + std::to_string(d) + "</duration><voice>" + std::to_string(v + 1) + "</voice></note>";
                x += p < 0 ? "<note><rest/>" + tail : "<note>" + pitchXml(p) + tail;
            }
        }
        if (auto it = last.find(int(m)); it != last.end()) x += it->second;
        x += "</measure>";
    }
    return x + "</part></score-partwise>";
}

// A (a melody over held bass notes), B (another melody), A again over a broken-chord bass: the return's accompaniment
// is new, its melody is A's note for note.
std::string variedReturnXml()
{
    const std::vector<Notes> melA = {{{72, 4}, {74, 4}, {76, 4}, {72, 4}}, {{79, 8}, {76, 8}}, {{77, 4}, {76, 4}, {74, 4}, {72, 4}}, {{74, 8}, {67, 8}}};
    const std::vector<Notes> melB = {{{81, 2}, {79, 2}, {77, 2}, {76, 2}, {74, 8}}, {{83, 4}, {81, 4}, {79, 8}}, {{77, 2}, {76, 2}, {74, 2}, {72, 2}, {71, 8}}, {{72, 16}}};
    const std::vector<Notes> held = {{{48, 16}}, {{52, 16}}, {{53, 16}}, {{43, 16}}};
    const std::vector<Notes> accB = {{{53, 8}, {50, 8}}, {{55, 8}, {52, 8}}, {{50, 8}, {43, 8}}, {{48, 16}}};
    auto broken = [](int root) {
        Notes n;
        for (int k = 0; k < 2; ++k)
            for (int p : {root, root + 7, root + 4, root + 7}) n.push_back({p, 2});
        return n;
    };
    const std::vector<Notes> brokenBass = {broken(48), broken(52), broken(53), broken(43)};
    std::vector<std::vector<Notes>> voices(2);
    for (const auto& [mel, acc] : {std::pair{melA, held}, std::pair{melB, accB}, std::pair{melA, brokenBass}}) {
        voices[0].insert(voices[0].end(), mel.begin(), mel.end());
        voices[1].insert(voices[1].end(), acc.begin(), acc.end());
    }
    return scoreXml(voices);
}

// One line, three sections of four bars: A lively, B calm (long notes, a bar's rest), A again.
std::string calmMiddleXml()
{
    const std::vector<Notes> a = {{{60, 4}, {62, 2}, {64, 2}, {60, 4}, {67, 4}}, {{67, 4}, {69, 2}, {71, 2}, {67, 4}, {74, 4}}, {{72, 8}, {-1, 8}}, {{60, 4}, {64, 4}, {67, 4}, {-1, 4}}};
    const std::vector<Notes> b = {{{72, 4}, {70, 2}, {68, 2}, {72, 4}, {65, 4}}, {{60, 8}, {62, 4}, {64, 4}}, {{60, 8}, {67, 8}}, {{-1, 16}}};
    std::vector<std::vector<Notes>> voices(1);
    for (const auto* sec : {&a, &b, &a}) voices[0].insert(voices[0].end(), sec->begin(), sec->end());
    return scoreXml(voices);
}

// Four bars, one line: quarter notes, a whole note last.
std::vector<std::vector<Notes>> fourBars()
{
    return {{{{60, 4}, {62, 4}, {64, 4}, {65, 4}}, {{67, 4}, {69, 4}, {71, 4}, {72, 4}}, {{72, 4}, {71, 4}, {69, 4}, {67, 4}}, {{60, 16}}}};
}

// Four bars with nothing in common (so that a repeat of two of them is the only likeness).
std::vector<std::vector<Notes>> fourUnlikeBars()
{
    return {{{{60, 4}, {64, 4}, {67, 4}, {72, 4}}, {{71, 8}, {69, 4}, {65, 4}}, {{62, 2}, {64, 2}, {65, 2}, {67, 2}, {69, 8}}, {{60, 16}}}};
}

std::string markXml(const char* level) { return std::string("<direction><direction-type><dynamics><") + level + "/></dynamics></direction-type></direction>"; }

// ---- a small graph runner (as the 64C and 64D tests) -----------------------------------------------------------------
fs::path scratch(const char* name)
{
    const fs::path d = fs::temp_directory_path() / "dnurbs_music_1223";
    fs::create_directories(d);
    return d / name;
}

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

// Read Music -> Form -> Form to Sequence (Form's Sections alone: they carry the intensities).
struct Sequence {
    std::vector<std::string> labels, roles;
    std::vector<double> width, height, length;
    std::string report;
};
Sequence sequenceOf(const std::string& xml, const char* file, const char* sizeBy = nullptr)
{
    G t;
    t.read("r", xml, file);
    t.add("fo", "music.form");
    t.add("mf", "music.map_form");
    CHECK(t.link("r", "Events", "fo", "Events") && t.link("r", "Bars", "fo", "Bars") && t.link("fo", "Sections", "mf", "Sections"));
    t.set("mf", "Gap", Value::number(0));
    if (sizeBy) t.set("mf", "Size By", Value::text(sizeBy));
    t.run();
    CHECK(t.error("fo").empty() && t.error("mf").empty());
    Sequence r;
    for (const Value& v : t.out("mf", "Labels")) r.labels.push_back(*v.asText());
    for (const Value& v : t.out("mf", "Roles")) r.roles.push_back(*v.asText());
    for (const Value& v : t.out("mf", "Masses")) {
        const ON_BoundingBox b = boxOf(v);
        r.length.push_back(b.m_max.x - b.m_min.x), r.width.push_back(b.m_max.y - b.m_min.y), r.height.push_back(b.m_max.z - b.m_min.z);
    }
    if (!t.out("mf", "Report").empty()) r.report = *t.out("mf", "Report")[0].asText();
    return r;
}

}  // namespace

// BWV 846 (one rhythm in every bar) read 11 sections, three of them one or two bars: its two-bar sequences counted as
// returns. Bars alike that often are the texture: a return there needs three bars, and no section is under Min Bars.
TEST(music_1223_1_form_at_the_pieces_scale)
{
    const auto s = scoreOf(exampleText("bwv846.musicxml"), "bwv846");
    const auto st = dn::music::analyse(s);
    std::printf("  bwv846: %s; %s; a return is %d bars, %.3f of bar pairs alike\n", labels(st.form).c_str(), st.form.kind.c_str(), st.form.returnBars, st.form.alike);
    CHECK(labels(st.form) == "A(1-6) B(7-11) C(12-14) B'(15-19) D(20-24) E(25-28) E'(29-32)");
    CHECK(st.form.returnBars == 3 && st.form.alike > 0.05);
    for (const auto& sec : st.form.sections) CHECK(sec.barTo - sec.barFrom + 1 >= 2);
    bool said = false;
    for (const auto& n : st.form.notes) said = said || n.find("bars are often alike here") != std::string::npos;
    CHECK(said);
    // Bars 15-19 bring bars 7-11 back a fifth lower: a return, moved.
    CHECK(st.form.sections.size() == 7 && st.form.sections[3].returnOf == 1);
    // Even in density, loudness and texture: the register alone differs, and the opening is the highest: no climax.
    CHECK(st.form.intensityBy == std::vector<std::string>{"register"});
    CHECK(dn::music::sectionRoles(s, st.form) == (std::vector<std::string>{"entrance", "development", "development", "development", "development", "development", "return"}));
    CHECK(has(st.form.climax, "no climax"));
    const std::string t = dn::music::structureText(s, st);
    CHECK(has(t, "Intensity: A ") && has(t, "from register") && has(t, "Roles: A entrance, B development"));
    // Pieces whose bars are seldom alike keep two-bar returns (the motif piece's theme comes back in bars 3-4 and 16-17).
    const auto m = scoreOf(exampleText("motif.musicxml"), "motif");
    const auto sm = dn::music::analyse(m);
    std::printf("  motif: %s; a return is %d bars\n", labels(sm.form).c_str(), sm.form.returnBars);
    CHECK(sm.form.returnBars == 2 && labels(sm.form) == "A(1-2) A'(3-4) B(5-15) A(16-17)");
    // Min Bars 4: no section under four bars.
    const auto f4 = dn::music::formOf(s, st.phrases, 0.75, 4);
    std::printf("  bwv846, Min Bars 4: %s\n", labels(f4).c_str());
    for (const auto& sec : f4.sections) CHECK(sec.barTo - sec.barFrom + 1 >= 4);
}

// A's melody back over a new accompaniment read A B B': the notes of the bars no longer matched. The melody's line alone
// now counts: A B A', the prime and a note saying what changed.
TEST(music_1223_2_return_over_changed_accompaniment)
{
    const auto s = scoreOf(variedReturnXml(), "varied");
    CHECK(s.bars.size() == 12);
    const auto st = dn::music::analyse(s);
    std::printf("  varied return: %s; %s\n", labels(st.form).c_str(), st.form.kind.c_str());
    CHECK(labels(st.form) == "A(1-4) B(5-8) A'(9-12)" && st.form.kind == "ternary (ABA)");
    CHECK(st.form.sections.size() == 3 && st.form.sections[2].returnOf == 0 && st.form.sections[2].melodyOnly);
    bool said = false;
    for (const auto& n : st.form.notes) said = said || n.find("A' (bars 9-12) brings back A's melody over a changed accompaniment") != std::string::npos;
    CHECK(said);
    std::string why;
    const auto j = dn::json::parse(dn::music::structureJson(s, st, "form"), &why);
    CHECK(j && j->get("form") && j->get("form")->get("sections") && j->get("form")->get("sections")->items.size() == 3);
    if (j && j->get("form") && j->get("form")->get("sections") && j->get("form")->get("sections")->items.size() == 3)
        CHECK(j->get("form")->get("sections")->items[2].str("changed") == "accompaniment" && j->get("form")->get("sections")->items[2].str("returns") == "A");
    // The return is denser (its broken-chord bass): more intense than A, and the piece's climax.
    CHECK(st.form.sections[2].intensity > st.form.sections[0].intensity);
}

// The climax was the densest middle section whatever it was: a calm middle of an ABA was "the climax" and came out the
// widest and tallest. Now: how intense each section is (0..1), a climax only when a section stands above the opening.
TEST(music_1223_3_intensity_and_climax)
{
    // The rondo: the refrain the same each time, B the calmest, C the peak.
    const auto r = scoreOf(exampleText("rondo.musicxml"), "rondo");
    const auto sr = dn::music::analyse(r);
    const auto& rs = sr.form.sections;
    CHECK(rs.size() == 5);
    if (rs.size() != 5) return;
    for (const auto& x : rs) std::printf("  rondo %s: intensity %.3f (density %.2f, high %d, texture %.2f, loudness %.0f)\n", x.label.c_str(), x.intensity, x.density, x.high, x.texture, x.loudness);
    CHECK(near(rs[0].intensity, rs[2].intensity) && near(rs[0].intensity, rs[4].intensity));
    CHECK(rs[1].intensity < rs[0].intensity && rs[3].intensity > rs[0].intensity && near(rs[3].density, 3.5625));
    CHECK(dn::music::sectionRoles(r, sr.form) == (std::vector<std::string>{"entrance", "development", "development", "climax", "return"}));
    CHECK(has(sr.form.climax, "the climax is C, the most intense section"));
    // A calm middle: no climax, and the summary says why.
    const auto c = scoreOf(calmMiddleXml(), "calm");
    const auto sc = dn::music::analyse(c);
    CHECK(labels(sc.form) == "A(1-4) B(5-8) A(9-12)");
    CHECK(dn::music::sectionRoles(c, sc.form) == (std::vector<std::string>{"entrance", "development", "return"}));
    CHECK(has(sc.form.climax, "no climax: the opening A"));
    const std::string t = dn::music::structureText(c, sc);
    CHECK(has(t, "Roles: A entrance, B development, A return (no climax: the opening A"));
    // The summary hands over a nodes call that runs as it is; its nodes carry the score's name (a second score's call
    // does not meet the first's nodes).
    {
        std::string why;
        const auto j = dn::json::parse(dn::music::structureJson(c, sc, "summary"), &why);
        const dn::json::Value* start = j ? j->get("start") : nullptr;
        const dn::json::Value* args = start ? start->get("arguments") : nullptr;
        CHECK(start && args && start->str("tool") == "nodes" && args->str("op") == "build" && args->str("out") == "Masses");
        if (args && args->get("nodes") && args->get("links") && args->get("bake")) {
            CHECK(args->get("nodes")->items.size() == 3 && args->get("nodes")->items[0].str("name") == "rd_calm" && args->get("nodes")->items[2].str("kind") == "music.map_form");
            CHECK(args->get("links")->items.size() == 3 && args->get("links")->items[2].s == "fo_calm.Sections -> seq_calm.Sections");
            CHECK(args->get("bake")->items.size() == 1 && args->get("bake")->items[0].s == "seq_calm");
        }
        CHECK(has(t, "Start: this answer's \"start\" is a nodes call that runs as it is"));
    }
    // The roles' rule by itself (map::assignRoles): a last section that is the peak is the climax; an even piece has none;
    // without intensities the longest middle section, as before.
    std::vector<mm::Section> s = {{"A", 0, 8, "", 0.4}, {"B", 8, 8, "", 0.5}, {"C", 16, 8, "", 0.9}};
    std::string why;
    mm::assignRoles(s, &why);
    CHECK(s[0].role == "entrance" && s[1].role == "development" && s[2].role == "climax" && has(why, "the climax is C"));
    s = {{"A", 0, 8, "", 0.50}, {"B", 8, 8, "", 0.52}, {"C", 16, 8, "", 0.51}};
    mm::assignRoles(s, &why);
    CHECK(s[1].role == "development" && s[2].role == "return" && has(why, "evenly intense"));
    s = {{"A", 0, 8, "", -1}, {"B", 8, 16, "", -1}, {"C", 24, 8, "", -1}, {"D", 32, 8, "", -1}};
    mm::assignRoles(s, &why);
    CHECK(s[1].role == "climax" && s[3].role == "return" && has(why, "intensities not known"));
    // The scale Form to Sequence sizes by: the least intense 0 and the most 1 when far apart; close together, around the middle.
    const std::vector<double> far = mm::intensityScale({{"A", 0, 8, "", 0.6}, {"B", 8, 8, "", 0.3}, {"C", 16, 8, "", 0.9}});
    CHECK(far.size() == 3 && near(far[1], 0) && near(far[2], 1) && near(far[0], 0.5));
    const std::vector<double> close = mm::intensityScale({{"A", 0, 8, "", 0.9}, {"B", 8, 8, "", 1.0}});
    CHECK(close.size() == 2 && near(close[0], 0.4) && near(close[1], 0.6));
    CHECK(mm::intensityScale({{"A", 0, 8, "", 0.9}, {"B", 8, 8, "", -1}}).empty());
}

// Form to Sequence sized each zone by its role alone: the rondo's three refrains came out three sizes and B as large as
// the refrain. Sized by intensity the same music comes back the same size.
TEST(music_1223_4_sequence_shows_the_form)
{
    const Sequence q = sequenceOf(exampleText("rondo.musicxml"), "rondo.musicxml");
    CHECK(q.labels == (std::vector<std::string>{"A", "B", "A", "C", "A"}) && q.height.size() == 5);
    if (q.height.size() != 5) return;
    for (size_t i = 0; i < 5; ++i) std::printf("  rondo %s %s: %.0f long, %.0f wide, %.0f high\n", q.labels[i].c_str(), q.roles[i].c_str(), q.length[i], q.width[i], q.height[i]);
    CHECK(near(q.height[0], q.height[2], 1e-3) && near(q.height[0], q.height[4], 1e-3) && near(q.width[0], q.width[2], 1e-3) && near(q.width[0], q.width[4], 1e-3));
    CHECK(q.height[1] < q.height[0] - 100 && q.height[3] > q.height[0] + 100);
    // The peak comes close to Shape's largest factors (1.4 wide, 2 high), the calmest to its smallest (0.6, 0.6), and
    // nothing leaves that range: Width 6000, Height 4000.
    CHECK(q.height[3] > 7000 && q.height[3] <= 8000 + 1e-3 && q.width[3] > 7500 && q.width[3] <= 8400 + 1e-3);
    CHECK(q.height[1] < 3000 && q.height[1] >= 2400 - 1e-3 && q.width[1] < 4200 && q.width[1] >= 3600 - 1e-3);
    CHECK(has(q.report, "sized by intensity") && has(q.report, "the climax is C"));
    // Size By role: each role's factors, as before (entrance 0.6 0.6, development 1 1, climax 1.4 2, return 0.8 0.7).
    const Sequence byRole = sequenceOf(exampleText("rondo.musicxml"), "rondo.musicxml", "role");
    CHECK(byRole.height.size() == 5);
    if (byRole.height.size() == 5)
        CHECK(near(byRole.height[0], 2400, 1e-3) && near(byRole.height[1], 4000, 1e-3) && near(byRole.height[2], 4000, 1e-3) && near(byRole.height[3], 8000, 1e-3) &&
              near(byRole.height[4], 2800, 1e-3) && has(byRole.report, "sized by role"));
    // A piece whose sections differ less stays off the extremes: BWV 846's seven zones (only the register differs, and
    // it sinks through the piece) keep clear of both ends of the range, the opening the tallest, and none is a climax.
    const Sequence b = sequenceOf(exampleText("bwv846.musicxml"), "bwv846.musicxml");
    CHECK(b.height.size() == 7);
    if (b.height.size() != 7) return;
    double lo = 1e300, hi = 0;
    for (double h : b.height) lo = std::min(lo, h), hi = std::max(hi, h);
    std::printf("  bwv846: heights %.0f to %.0f\n", lo, hi);
    CHECK(lo > 2400 + 500 && hi < 8000 - 500 && near(b.height[0], hi, 1e-6));
    for (const std::string& role : b.roles) CHECK(role != "climax");
    CHECK(has(b.report, "no climax"));
    // Sections typed with no intensity and no events: by role, and Size By intensity says what it needs.
    G t;
    t.add("f", "music.map_form");
    t.set("f", "Sections", Value::text("A 0 16\nB 16 16\nC 32 16\nA' 48 8"));
    t.set("f", "Size By", Value::text("intensity"));
    t.run();
    CHECK(has(t.error("f"), "needs each section's intensity"));
    t.set("f", "Sections", Value::text("A 0 16 intensity=0.5\nB 16 16 intensity=0.2\nA 32 16 intensity=0.5"));
    t.run();
    CHECK(t.error("f").empty() && t.out("f", "Masses").size() == 3);
    if (t.out("f", "Masses").size() == 3) CHECK(near(boxOf(t.out("f", "Masses")[0]).m_max.z, boxOf(t.out("f", "Masses")[2]).m_max.z, 1e-3) && boxOf(t.out("f", "Masses")[1]).m_max.z < boxOf(t.out("f", "Masses")[0]).m_max.z - 100);
}

// Only <sound dynamics=> and a note's own dynamics= gave a velocity: a score marked p, f, ff read 90 on every note, and
// velocity to thickness came out one thickness. Marks and hairpins now read.
TEST(music_1223_5_dynamic_marks_and_hairpins)
{
    const auto s = scoreOf(scoreXml(fourBars(), {{0, markXml("p")}, {1, markXml("f")}, {2, markXml("ff")}, {3, markXml("pp")}}), "marks");
    std::vector<int> v;
    for (const auto& e : s.events)
        if (e.pitch >= 0) v.push_back(e.velocity);
    CHECK(v.size() == 13);
    if (v.size() == 13) CHECK(v[0] == 49 && v[3] == 49 && v[4] == 96 && v[7] == 96 && v[8] == 112 && v[12] == 33);
    bool said = false;
    for (const auto& n : s.notes) said = said || n.find("4 dynamic marks read as velocities") != std::string::npos;
    CHECK(said);
    // A hairpin from p (bar 1) to the f at bar 3: bar 2's quarters rise 49 -> 96 evenly; with no mark at its end, one step.
    const std::string open = R"(<direction><direction-type><wedge type="crescendo"/></direction-type></direction>)";
    const std::string stop = R"(<direction><direction-type><wedge type="stop"/></direction-type></direction>)";
    const auto h = scoreOf(scoreXml(fourBars(), {{0, markXml("p")}, {1, open}, {2, stop + markXml("f")}}), "hairpin");
    v.clear();
    for (const auto& e : h.events)
        if (e.pitch >= 0) v.push_back(e.velocity);
    CHECK(v.size() == 13);
    if (v.size() == 13) {
        std::printf("  hairpin: %d %d %d %d | %d\n", v[4], v[5], v[6], v[7], v[8]);
        CHECK(v[3] == 49 && v[4] == 49 && v[5] == 61 && v[6] == 73 && v[7] == 84 && v[8] == 96);
    }
    const std::string dim = R"(<direction><direction-type><wedge type="diminuendo"/></direction-type></direction>)";
    const auto d = scoreOf(scoreXml(fourBars(), {{0, markXml("mf") + dim}, {1, stop}}), "dim");
    v.clear();
    for (const auto& e : d.events)
        if (e.pitch >= 0) v.push_back(e.velocity);
    if (v.size() == 13) CHECK(v[0] == 80 && v[1] == 76 && v[3] == 68 && v[4] == 64 && v[12] == 64);
    // A note's own dynamics= still wins, and a <sound dynamics=> is a level as before.
    const auto own = scoreOf(scoreXml(fourBars(), {{0, markXml("p")}, {1, R"(<direction><sound dynamics="140"/></direction>)"}}), "sound");
    v.clear();
    for (const auto& e : own.events)
        if (e.pitch >= 0) v.push_back(e.velocity);
    if (v.size() == 13) CHECK(v[0] == 49 && v[4] == 126 && v[12] == 126);
}

// Repeat signs were not read: a piece written |: A :| B was A B, half as long as it sounds. Played out now, with first and
// second endings; the bars keep their written numbers as labels, and repeats=written (ReadOptions) keeps the measures.
TEST(music_1223_6_repeats_played_out)
{
    const std::string fwd = R"(<barline location="left"><repeat direction="forward"/></barline>)";
    const std::string back = R"(<barline location="right"><repeat direction="backward"/></barline>)";
    auto order = [](const dn::music::Score& s) {
        std::string t;
        for (const auto& b : s.bars) t += (t.empty() ? "" : " ") + b.label;
        return t;
    };
    const auto s = scoreOf(scoreXml(fourBars(), {{0, fwd}}, {{1, back}}), "repeat");
    CHECK(order(s) == "1 2 1 2 3 4" && s.bars.size() == 6 && near(s.length, 24) && s.noteCount() == 21);
    bool said = false;
    for (const auto& n : s.notes) said = said || n.find("repeats played out: 4 written measures are 6 bars as played") != std::string::npos;
    CHECK(said);
    // The repeated bars' notes are there again, eight beats later, in bars 3 and 4.
    int inBar3 = 0;
    bool inPlace = true;
    for (const auto& e : s.events)
        if (e.pitch >= 0 && e.bar == 3) ++inBar3, inPlace = inPlace && e.start >= 8 - 1e-9 && e.start < 12;
    CHECK(inPlace);
    CHECK(inBar3 == 4);
    // The form hears the repeat: A A B (on bars with nothing else in common; fourBars' two rising bars are alike moved).
    const auto u = scoreOf(scoreXml(fourUnlikeBars(), {{0, fwd}}, {{1, back}}), "repeat");
    const auto st = dn::music::analyse(u);
    std::printf("  repeat: %s; %s\n", labels(st.form).c_str(), st.form.kind.c_str());
    CHECK(order(u) == "1 2 1 2 3 4" && labels(st.form) == "A(1-2) A(3-4) B(5-6)");
    // Played four times (times="4"): four sections of the same music, not A A and one of double length.
    const std::string back4 = R"(<barline location="right"><repeat direction="backward" times="4"/></barline>)";
    const auto u4 = scoreOf(scoreXml(fourUnlikeBars(), {{0, fwd}}, {{1, back4}}), "four times");
    const auto st4 = dn::music::analyse(u4);
    std::printf("  four times: %s; %s\n", labels(st4.form).c_str(), st4.form.kind.c_str());
    CHECK(order(u4) == "1 2 1 2 1 2 1 2 3 4" && labels(st4.form) == "A(1-2) A(3-4) A(5-6) A(7-8) B(9-10)");
    // A backward repeat alone goes back to the start; first and second endings: 1 2 [1. 3] 1 2 [2. 4].
    CHECK(order(scoreOf(scoreXml(fourBars(), {}, {{1, back}}), "back")) == "1 2 1 2 3 4");
    const std::string e1 = R"(<barline location="left"><ending number="1" type="start"/></barline>)";
    const std::string e1stop = R"(<barline location="right"><ending number="1" type="stop"/><repeat direction="backward"/></barline>)";
    const std::string e2 = R"(<barline location="left"><ending number="2" type="start"/></barline>)";
    const std::string e2stop = R"(<barline location="right"><ending number="2" type="discontinue"/></barline>)";
    CHECK(order(scoreOf(scoreXml(fourBars(), {{0, fwd}, {2, e1}, {3, e2}}, {{2, e1stop}, {3, e2stop}}), "endings")) == "1 2 3 1 2 4");
    // Two repeated strains: |: 1 2 :||: 3 4 :|.
    CHECK(order(scoreOf(scoreXml(fourBars(), {{0, fwd}, {2, fwd}}, {{1, back}, {3, back}}), "strains")) == "1 2 1 2 3 4 3 4");
    // As written, when asked.
    dn::music::ReadOptions written;
    written.expandRepeats = false;
    const auto w = scoreOf(scoreXml(fourBars(), {{0, fwd}}, {{1, back}}), "written", written);
    CHECK(order(w) == "1 2 3 4" && w.noteCount() == 13);
    // A score without repeats reads as before.
    CHECK(order(scoreOf(scoreXml(fourBars()), "plain")) == "1 2 3 4");
}

// The analysis on a long score: BWV 846's 32 bars written out thirty times (960 bars, 15360 notes; made here, not a
// piece). The form compared bars through a map of pairs; it is a table now.
TEST(music_1223_7_long_score_time)
{
    const auto one = scoreOf(exampleText("bwv846.musicxml"), "bwv846");
    dn::music::Score big = one;
    big.events.clear(), big.bars.clear();
    const int copies = 30;
    for (int k = 0; k < copies; ++k) {
        for (auto b : one.bars) {
            b.start += one.length * k, b.number += int(one.bars.size()) * k;
            big.bars.push_back(b);
        }
        for (auto e : one.events) {
            e.start += one.length * k, e.bar += int(one.bars.size()) * k;
            big.events.push_back(e);
        }
    }
    big.length = one.length * copies;
    CHECK(big.bars.size() == 960 && big.noteCount() == 15360);
    auto t0 = std::chrono::steady_clock::now();
    const auto phrases = dn::music::phrasesOf(big, dn::music::chordsOf(big));
    const auto f = dn::music::formOf(big, phrases);
    const double formSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    t0 = std::chrono::steady_clock::now();
    const auto st = dn::music::analyse(big);
    const double allSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  960 bars, 15360 notes: form %.2f s (%zu sections, %s), the whole analysis %.2f s\n", formSeconds, f.sections.size(), f.kind.c_str(), allSeconds);
    // The thirty copies read alike: each has the first one's sections, under the same letters. (Among 460 000 pairs of bars
    // a four-bar repeat can be chance: a return is five bars or more here, so a copy has five sections, not the piece's
    // own seven.)
    const size_t per = f.sections.size() / size_t(copies);
    std::printf("  a return is %d bars; %zu sections a copy\n", f.returnBars, per);
    CHECK(f.sections.size() % size_t(copies) == 0 && per >= 2 && f.returnBars >= 3);
    if (per >= 2 && f.sections.size() == per * size_t(copies)) {
        bool same = true;
        for (size_t i = per; i < f.sections.size(); ++i)
            same = same && f.sections[i].label == f.sections[i - per].label && f.sections[i].barFrom == f.sections[i - per].barFrom + 32;
        CHECK(same && f.sections[per].label == "A" && f.sections[per].barFrom == 33);
    }
    CHECK(formSeconds < 10 && allSeconds < 60);
    // The summary of a piece with so many sections stays short: its lists and its JSON give the first 24 and say how
    // many there are; op=form gives every one.
    const std::string text = dn::music::structureText(big, st);
    const size_t all = st.form.sections.size();
    CHECK(has(text, "... and " + std::to_string(all - 24) + " more (" + std::to_string(all) + " sections: read_music op=form lists every one)"));
    CHECK(has(text, "Space: music.form's Sections as they are into music.map_form"));
    size_t longest = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        longest = std::max(longest, nl - at);
        at = nl + 1;
    }
    std::printf("  summary text %zu bytes, its longest line %zu\n", text.size(), longest);
    CHECK(longest < 2000);
    std::string why;
    const auto js = dn::json::parse(dn::music::structureJson(big, st, "summary"), &why);
    const auto jf = dn::json::parse(dn::music::structureJson(big, st, "form"), &why);
    CHECK(js && js->get("form") && js->get("form")->get("sections") && js->get("form")->get("sections")->items.size() == 24 &&
          js->get("form")->get("sections_count") && js->get("form")->get("sections_count")->n == double(all) && !js->get("form")->get("sections_text"));
    CHECK(jf && jf->get("form") && jf->get("form")->get("sections") && jf->get("form")->get("sections")->items.size() == all && jf->get("form")->get("sections_text"));
}

// music.map_solid_void refused Margin 0 (a wall exactly as long as the piece, to stand on a mass's face).
TEST(music_1223_8_wall_without_margin)
{
    G t;
    // Two bars of quarter notes with three rests: on beat 2, at the start of bar 2, and the piece's last beat.
    const std::vector<std::vector<Notes>> voices = {{{{60, 4}, {-1, 4}, {64, 4}, {65, 4}}, {{-1, 4}, {69, 4}, {71, 4}, {-1, 4}}}};
    t.read("r", scoreXml(voices), "margin.musicxml");
    t.add("w", "music.map_solid_void");
    CHECK(t.link("r", "Events", "w", "Events"));
    t.set("w", "Margin", Value::number(0));
    t.run();
    CHECK(t.error("w").empty());
    CHECK(t.out("w", "Wall").size() == 1 && t.out("w", "Openings").size() == 3);
    if (t.out("w", "Wall").size() != 1) return;
    // The wall is as long as the piece (8 beats x 1000) and one band high (3000): nothing round it.
    const ON_BoundingBox b = boxOf(t.out("w", "Wall")[0]);
    std::printf("  wall with no margin: %.0f x %.0f\n", b.m_max.x - b.m_min.x, b.m_max.z - b.m_min.z);
    CHECK(near(b.m_min.x, 0, 1e-3) && near(b.m_max.x, 8000, 1e-3) && near(b.m_max.z - b.m_min.z, 3000, 1e-3));
    // The last rest cuts a notch out of the wall's end rather than being left out: the wall's volume is the band less
    // the three openings (each a beat long, 0.6 of the band high, Thickness 300 deep).
    const ON_Brep* wall = ON_Brep::Cast(t.out("w", "Wall")[0].asGeometry()->get());
    CHECK(wall != nullptr);
    if (wall) {
        const double volume = dn::brepVolume(*wall).value;
        const double full = 8000.0 * 3000 * 300, hole = 1000.0 * 1800 * 300;
        std::printf("  volume %.4g (the band %.4g, three openings %.4g)\n", volume, full, 3 * hole);
        CHECK(near(volume, full - 3 * hole, 1e-3 * full));
    }
    // A negative margin is still refused.
    t.set("w", "Margin", Value::number(-1));
    t.run();
    CHECK(has(t.error("w"), "Margin"));
}

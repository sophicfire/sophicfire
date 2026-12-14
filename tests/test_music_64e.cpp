// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64E (docs/commands/batch64_music_space.md, "64E 例子和打分"): the three scores of the batch-64 examples
// (examples/batch64/*.musicxml, written by examples/batch64/make_scores.py) read and analysed as the examples and the
// scoring tasks expect. BWV 846 bars 1-32 are encoded by hand from the public-domain notes (tests/music_scores_by_hand.h
// keeps the same table); the rondo and the motif piece were written for the examples. Nothing downloaded.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Music.h"
#include "core/MusicAnalysis.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeValue.h"
#include "music_scores_by_hand.h"
#include "testing.h"

namespace {

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }

std::string exampleText(const char* name)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/examples/batch64/" + name, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

dn::music::Score scoreOf(const std::string& xml, const char* name)
{
    dn::music::Score s;
    std::string why;
    if (!dn::music::readMusicXml(xml, s, why)) std::printf("  not read: %s\n", why.c_str());
    s.name = name;
    return s;
}

bool sameEvents(const dn::music::Score& a, const dn::music::Score& b, size_t count)
{
    if (a.events.size() < count || b.events.size() < count) return false;
    for (size_t i = 0; i < count; ++i) {
        const auto &x = a.events[i], &y = b.events[i];
        if (!near(x.start, y.start) || !near(x.duration, y.duration) || x.pitch != y.pitch || x.voice != y.voice || x.bar != y.bar) {
            std::printf("  event %zu differs: %g %g %d / %g %g %d\n", i, x.start, x.duration, x.pitch, y.start, y.duration, y.pitch);
            return false;
        }
    }
    return true;
}

std::string labels(const dn::music::Form& f)
{
    std::string t;
    for (const auto& s : f.sections) t += (t.empty() ? "" : " ") + s.label + "(" + std::to_string(s.barFrom) + "-" + std::to_string(s.barTo) + ")";
    return t;
}

}  // namespace

TEST(music_64e_1_bwv846_example_file)
{
    const std::string text = exampleText("bwv846.musicxml");
    CHECK(!text.empty());
    const auto file = scoreOf(text, "bwv846");
    const auto byHand = scoreOf(dn_test_music::bwv846Bars(32, "Praeludium I (BWV 846), bars 1-32"), "bwv846");
    // 32 bars, five-note chords broken as in bars 1-4: 16 notes and 4 rests a bar (the tied note counted once).
    CHECK(file.bars.size() == 32 && byHand.bars.size() == 32);
    CHECK(file.noteCount() == 32 * 16);
    CHECK(file.events.size() == byHand.events.size() && sameEvents(file, byHand, byHand.events.size()));
    // Bars 1-4 are the earlier cards' encoding.
    const auto four = scoreOf(dn_test_music::bwv846Bars1to4(), "four");
    CHECK(sameEvents(file, four, four.events.size()));
    // The bass sinks from C4 (bar 1) to G2 (the dominant pedal, bars 24-31) and C2 (bar 32).
    int low1 = 999, low24 = 999, low32 = 999;
    for (const auto& e : file.events) {
        if (e.pitch < 0) continue;
        if (e.bar == 1) low1 = std::min(low1, e.pitch);
        if (e.bar == 24) low24 = std::min(low24, e.pitch);
        if (e.bar == 32) low32 = std::min(low32, e.pitch);
    }
    CHECK(low1 == 60 && low24 == 43 && low32 == 36);
    const auto st = dn::music::analyse(file);
    const std::string t = dn::music::structureText(file, st);
    std::printf("%s\n", t.c_str());
    CHECK(t.find("32 bars, 512 notes") != std::string::npos);
    CHECK(t.find("Harmony: C | Dm7/C | G7/B | C") != std::string::npos);
    CHECK(st.density.size() == 32);
    // The broken-chord motif runs through the whole piece.
    CHECK(!st.motifs.empty() && st.motifs[0].length == 6 && st.motifs[0].occurrences.size() >= 60);
}

TEST(music_64e_2_rondo_example)
{
    const auto s = scoreOf(exampleText("rondo.musicxml"), "rondo");
    CHECK(s.bars.size() == 20);
    const auto st = dn::music::analyse(s);
    std::printf("%s\n", dn::music::structureText(s, st).c_str());
    CHECK(labels(st.form) == "A(1-4) B(5-8) A(9-12) C(13-16) A(17-20)");
    CHECK(st.form.kind == "rondo (ABACA)");
    const auto roles = dn::music::sectionRoles(s, st.form);
    CHECK(roles == (std::vector<std::string>{"entrance", "development", "development", "climax", "return"}));
    CHECK(dn::music::sectionsText(st.form) == "A 0 16; B 16 16; A 32 16; C 48 16; A 64 16");
    // C is the densest: 4 notes a beat.
    const int peak = dn::music::densityPeak(st.density);
    CHECK(peak >= 12 && peak <= 15);
}

TEST(music_64e_3_motif_example)
{
    const auto s = scoreOf(exampleText("motif.musicxml"), "motif");
    CHECK(s.bars.size() == 17);
    const auto st = dn::music::analyse(s);
    std::printf("%s\n", dn::music::structureText(s, st).c_str());
    CHECK(!st.motifs.empty());
    if (st.motifs.empty()) return;
    const auto& m = st.motifs[0];
    for (const auto& o : m.occurrences) std::printf("  bar %d: %s\n", o.bar, o.relation().c_str());
    CHECK(m.length == 5 && m.intervals == (std::vector<int>{3, -2, 4, 3}));
    const std::vector<std::pair<int, std::string>> want = {{1, "theme"},           {3, "transposition +5"}, {5, "inversion at +8"},
                                                            {7, "retrograde"},      {9, "retrograde inversion at +8"},
                                                            {11, "augmentation x2"}, {15, "diminution x1/2"}, {16, "repeat"}};
    CHECK(m.occurrences.size() == want.size());
    for (size_t i = 0; i < want.size() && i < m.occurrences.size(); ++i) {
        CHECK(m.occurrences[i].bar == want[i].first);
        CHECK(m.occurrences[i].relation() == want[i].second);
        CHECK(m.occurrences[i].exact);
    }
    CHECK(st.motifs.size() == 1);
}

TEST(music_64e_4_what_the_scoring_agents_missed)
{
    // A Plane input reads the world planes by name (an agent typed "XZ" for a facade's plane and was refused).
    const auto xz = dn::nodes::readPlaneText("XZ"), front = dn::nodes::readPlaneText("Front"), xy = dn::nodes::readPlaneText("xy");
    const auto yz = dn::nodes::readPlaneText("YZ");
    CHECK(xz && front && xy && yz);
    if (xz && front && xy && yz) {
        CHECK(near(xz->zaxis.y, -1) && near(xz->yaxis.z, 1) && near(front->zaxis.y, -1));
        CHECK(near(xy->zaxis.z, 1) && near(yz->zaxis.x, 1));
    }
    CHECK(!dn::nodes::readPlaneText("XQ"));
    const auto typed = dn::nodes::convert(dn::nodes::Value::text("XZ"), dn::nodes::Type::Plane);
    CHECK(typed && typed->asPlane() && near(typed->asPlane()->zaxis.y, -1));
    // The motif and form mappings name the analysis nodes that feed them (an agent copied op=motifs by hand). The
    // kinds' sentences are added when the list of kinds is first used.
    CHECK(dn::nodes::findKind("music.map_motif") && dn::nodes::findKind("music.map_form"));
    CHECK(dn::nodes::kindDescription("music.map_motif").find("music.motifs") != std::string::npos);
    CHECK(dn::nodes::kindDescription("music.map_form").find("music.form") != std::string::npos);
    // The summary's Space line names the per-bar mappings (an agent counted notes by hand for a density facade).
    const auto s = scoreOf(exampleText("rondo.musicxml"), "rondo");
    const std::string t = dn::music::structureText(s, dn::music::analyse(s));
    CHECK(t.find("music.map_density") != std::string::npos && t.find("music.map_solid_void") != std::string::npos);
}

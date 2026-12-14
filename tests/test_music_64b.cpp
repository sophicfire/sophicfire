// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64B (docs/commands/batch64_music_space.md, "64B 分析节点"): metre and strong beats, motifs and their
// transformations, form, interval ratios, density, the structure summary on BWV 846 bars 1-4, and the analysis nodes
// (core/MusicAnalysis.h, core/nodes/KindsMusicAnalysis.cpp). Every score is written here by hand (or in
// tests/music_scores_by_hand.h); nothing downloaded.
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Music.h"
#include "core/MusicAnalysis.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "music_scores_by_hand.h"
#include "opennurbs.h"
#include "testing.h"

using dn::music::Score;

namespace {

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) < tol; }

// ---- MusicXML written from a list of notes ---------------------------------------------------------------------------

struct N {
    std::vector<int> pitches;  // empty: a rest; several: a chord
    int dur = 1;               // in divisions
    int voice = 1;
};
N n(int pitch, int dur, int voice = 1) { return N{{pitch}, dur, voice}; }
N chord(std::vector<int> p, int dur, int voice = 1) { return N{std::move(p), dur, voice}; }
N r(int dur, int voice = 1) { return N{{}, dur, voice}; }

std::string pitchXml(int midi)
{
    static const char* const names[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
    static const int alters[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    std::string s = "<pitch><step>" + std::string(names[midi % 12]) + "</step>";
    if (alters[midi % 12]) s += "<alter>1</alter>";
    return s + "<octave>" + std::to_string(midi / 12 - 1) + "</octave></pitch>";
}

// One part; each measure's notes voice by voice (a <backup> before each further voice).
std::string xmlOf(int beats, int beatType, int divisions, const std::vector<std::vector<N>>& measures, int fifths = 0, bool pickup = false)
{
    std::string x = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Line</part-name></score-part></part-list><part id="P1">)";
    for (size_t m = 0; m < measures.size(); ++m) {
        const bool pick = pickup && m == 0;
        x += "<measure number=\"" + std::to_string(pickup ? m : m + 1) + "\"" + (pick ? " implicit=\"yes\"" : "") + ">";
        if (m == 0)
            x += "<attributes><divisions>" + std::to_string(divisions) + "</divisions><key><fifths>" + std::to_string(fifths) + "</fifths></key><time><beats>" +
                 std::to_string(beats) + "</beats><beat-type>" + std::to_string(beatType) + "</beat-type></time></attributes>";
        int voice = -1, sinceVoice = 0;
        for (const N& note : measures[m]) {
            if (voice >= 0 && note.voice != voice) {
                x += "<backup><duration>" + std::to_string(sinceVoice) + "</duration></backup>";
                sinceVoice = 0;
            }
            voice = note.voice;
            sinceVoice += note.dur;
            const std::string tail = "<duration>" + std::to_string(note.dur) + "</duration><voice>" + std::to_string(note.voice) + "</voice></note>";
            if (note.pitches.empty()) x += "<note><rest/>" + tail;
            for (size_t k = 0; k < note.pitches.size(); ++k) x += std::string("<note>") + (k ? "<chord/>" : "") + pitchXml(note.pitches[k]) + tail;
        }
        x += "</measure>";
    }
    return x + "</part></score-partwise>";
}

Score scoreOf(const std::string& xml, const char* name = "test")
{
    Score s;
    std::string why;
    if (!dn::music::readMusicXml(xml, s, why)) std::printf("  not read: %s\n", why.c_str());
    s.name = name;
    return s;
}

Score bwv846()
{
    Score s = scoreOf(dn_test_music::bwv846Bars1to4(), "bwv846");
    return s;
}

// ---- the hand-written theme and its transformations (4/4, divisions 4: a quarter is 4) -------------------------------
// Theme C4 q, D4 e, E4 e, C4 q, G4 q (intervals +2 +2 -4 +7), each statement followed by a bar's rest.
std::vector<std::vector<N>> themePiece()
{
    const std::vector<N> rest = {r(16)};
    return {
        {n(60, 4), n(62, 2), n(64, 2), n(60, 4), n(67, 4)},  // 1 theme
        rest,
        {n(60, 4), n(58, 2), n(56, 2), n(60, 4), n(53, 4)},  // 3 inversion (-2 -2 +4 -7)
        rest,
        {n(67, 4), n(60, 4), n(64, 2), n(62, 2), n(60, 4)},  // 5 retrograde
        rest,
        {n(60, 8), n(62, 4), n(64, 4)},                      // 7-8 augmentation (x2)
        {n(60, 8), n(67, 8)},
        rest,
        {n(67, 4), n(69, 2), n(71, 2), n(67, 4), n(74, 4)},  // 10 transposition +7
        rest,
        {n(53, 4), n(60, 4), n(56, 2), n(58, 2), n(60, 4)},  // 12 retrograde inversion
        rest,
        {n(60, 2), n(62, 1), n(64, 1), n(60, 2), n(67, 2), r(8)},  // 14 diminution (x1/2)
    };
}

// A (4 bars), B (4 bars), A again; C for the rondo. 4/4, divisions 2 (an eighth is 1).
std::vector<N> barsA(int k)
{
    const std::vector<std::vector<N>> a = {{n(60, 2), n(62, 2), n(64, 2), n(65, 2)},
                                           {n(67, 4), n(64, 4)},
                                           {n(65, 2), n(62, 2), n(59, 2), n(62, 2)},
                                           {n(60, 4), r(4)}};
    return a[size_t(k)];
}
std::vector<N> barsB(int k)
{
    const std::vector<std::vector<N>> b = {{n(69, 1), n(71, 1), n(72, 1), n(71, 1), n(69, 1), n(67, 1), n(69, 1), n(71, 1)},
                                           {n(72, 3), n(74, 1), n(76, 2), n(74, 2)},
                                           {n(72, 1), n(71, 1), n(69, 1), n(67, 1), n(66, 2), n(67, 2)},
                                           {n(69, 4), n(67, 2), r(2)}};
    return b[size_t(k)];
}
std::vector<N> barsC(int k)
{
    const std::vector<std::vector<N>> c = {{n(57, 6), n(59, 2)},
                                           {n(60, 1), n(60, 1), n(62, 1), n(62, 1), n(64, 4)},
                                           {n(53, 2), n(57, 2), n(60, 2), n(65, 2)},
                                           {n(64, 3), n(62, 1), r(4)}};
    return c[size_t(k)];
}

std::vector<std::vector<N>> sections(const std::string& letters)
{
    std::vector<std::vector<N>> m;
    for (char c : letters)
        for (int k = 0; k < 4; ++k) m.push_back(c == 'A' ? barsA(k) : c == 'B' ? barsB(k) : barsC(k));
    return m;
}

std::string labels(const dn::music::Form& f)
{
    std::string t;
    for (const auto& s : f.sections) t += (t.empty() ? "" : " ") + s.label + "(" + std::to_string(s.barFrom) + "-" + std::to_string(s.barTo) + ")";
    return t;
}

}  // namespace

TEST(music_64b_1_metre_and_strong_beats)
{
    using dn::music::meterOf;
    // 6/8: two big beats of a dotted quarter; 3/4: three; 4/4 with a medium third beat; 12/8 four; 5/8 2+3; 2/2 two halves.
    const auto m68 = meterOf(6, 8), m34 = meterOf(3, 4), m44 = meterOf(4, 4), m128 = meterOf(12, 8), m58 = meterOf(5, 8), m22 = meterOf(2, 2);
    CHECK(m68.compound && m68.beats.size() == 2 && near(m68.beats[1], 1.5) && m68.weights == (std::vector<int>{3, 1}) && near(m68.length(), 3));
    CHECK(!m34.compound && m34.beats == (std::vector<double>{0, 1, 2}) && m34.weights == (std::vector<int>{3, 1, 1}));
    CHECK(m44.weights == (std::vector<int>{3, 1, 2, 1}));
    CHECK(m128.compound && m128.beats == (std::vector<double>{0, 1.5, 3, 4.5}) && m128.weights == (std::vector<int>{3, 1, 2, 1}));
    CHECK(m58.irregular && m58.groups == (std::vector<int>{2, 3}) && m58.beats == (std::vector<double>{0, 1}) && m58.weights == (std::vector<int>{3, 2}));
    CHECK(meterOf(7, 8).groups == (std::vector<int>{2, 2, 3}));
    CHECK(m22.beats == (std::vector<double>{0, 2}));
    CHECK(m68.name() == "6/8 (compound duple)" && m34.name() == "3/4 (simple triple)");
    CHECK(dn::music::meterText(m68) == "6/8 (compound duple): 2 big beats (0, 1.5); strong 0");
    CHECK(dn::music::meterText(m44) == "4/4 (simple quadruple): 4 big beats (0, 1, 2, 3); strong 0, medium 2");
    // Positions (quarter notes from the bar line): 6/8's second big beat at 1.5 (64A's beat), an eighth between is 0.
    CHECK(dn::music::bigBeatAt(m68, 1.0, 3) == 1 && dn::music::bigBeatAt(m68, 1.5, 3) == 2 && dn::music::bigBeatAt(m68, 2.5, 3) == 2);
    CHECK(dn::music::accentAt(m68, 0, 3) == 3 && dn::music::accentAt(m68, 1.5, 3) == 1 && dn::music::accentAt(m68, 0.5, 3) == 0);
    CHECK(dn::music::accentAt(m44, 2, 4) == 2 && dn::music::accentAt(m44, 1, 4) == 1 && dn::music::accentAt(m44, 2.5, 4) == 0);
    // A 3/4 pickup of one quarter counts from its end: its note is the third beat.
    CHECK(dn::music::bigBeatAt(m34, 0, 1) == 3 && dn::music::accentAt(m34, 0, 1) == 1);

    // Read from scores: 6/8 eighths and dotted quarters, and 3/4 with a pickup; through the Bars and Beats node.
    const Score s68 = scoreOf(xmlOf(6, 8, 2, {{n(60, 1), n(62, 1), n(64, 1), n(65, 1), n(67, 1), n(69, 1)}, {n(72, 3), n(67, 3)}}));
    const Score s34 = scoreOf(xmlOf(3, 4, 1, {{n(55, 1)}, {n(60, 1), n(64, 1), n(67, 1)}, {n(72, 3)}}, 0, true));
    CHECK(s68.bars.size() == 2 && s34.bars.size() == 3 && near(s34.bars[0].length, 1));
    using namespace dn::nodes;
    dn::Document doc;
    dn::music::Score k68 = s68, k34 = s34;
    k68.name = "six", k34.name = "three";
    dn::music::keepScore(doc, k68, "t");
    dn::music::keepScore(doc, k34, "t");
    for (const char* name : {"six", "three"}) {
        Graph g;
        const NodeId rd = g.add("music.read"), bars = g.add("music.bars");
        g.setValue(rd, "Name", Data{Value::text(name)});
        g.setValue(rd, "Rests", Data{Value::boolean(false)});
        CHECK(g.connect(rd, "Events", bars, "Events") && g.connect(rd, "Bars", bars, "Bars"));
        Evaluator ev(g);
        EvalContext ctx;
        ctx.model = &doc;
        ev.runAll(ctx);
        const NodeState* st = g.state(bars);
        CHECK(st && st->error.empty());
        if (!st || !st->error.empty()) continue;
        const NodeKind* kd = g.kindOf(bars);
        const Data& acc = st->outputs[size_t(kd->outputIndex("Accents"))];
        const Data& strong = st->outputs[size_t(kd->outputIndex("Strong"))];
        const Data& report = st->outputs[size_t(kd->outputIndex("Report"))];
        const auto attrs = acc.empty() ? nullptr : attr::attributesOf(*acc[0].asGeometry());
        const auto* big = attrs ? attrs->find("big_beat") : nullptr;
        const auto* accent = attrs ? attrs->find("accent") : nullptr;
        CHECK(big && accent);
        if (!big || !accent) continue;
        if (std::string(name) == "six") {
            CHECK(big->ints == (std::vector<long long>{1, 1, 1, 2, 2, 2, 1, 2}));
            CHECK(accent->ints == (std::vector<long long>{3, 0, 0, 1, 0, 0, 3, 1}));
            CHECK(strong.size() == 2 && *strong[0].asText() == "0");
            CHECK(report[0].asText()->find("6/8 (compound duple): 2 big beats (0, 1.5)") != std::string::npos);
        } else {
            CHECK(big->ints == (std::vector<long long>{3, 1, 2, 3, 1}));
            CHECK(accent->ints == (std::vector<long long>{1, 3, 1, 1, 3}));
            CHECK(report[0].asText()->find("3/4 (simple triple): 3 big beats (0, 1, 2)") != std::string::npos);
        }
    }
}

TEST(music_64b_2_motif_transformations)
{
    const Score s = scoreOf(xmlOf(4, 4, 4, themePiece()));
    CHECK(s.bars.size() == 14 && s.noteCount() == 35);
    const auto motifs = dn::music::motifsOf(s);
    CHECK(!motifs.empty());
    if (motifs.empty()) return;
    const auto& m = motifs[0];
    for (const auto& o : m.occurrences) std::printf("  bar %d: %s\n", o.bar, o.relation().c_str());
    CHECK(m.length == 5 && m.intervals == (std::vector<int>{2, 2, -4, 7}) && m.contour == "++-+");
    // Every statement found and named: theme, inversion, retrograde, augmentation, transposition, retrograde inversion,
    // diminution.
    const std::vector<std::pair<int, std::string>> want = {{1, "theme"},           {3, "inversion"},       {5, "retrograde"},
                                                            {7, "augmentation x2"}, {10, "transposition +7"}, {12, "retrograde inversion"},
                                                            {14, "diminution x1/2"}};
    CHECK(m.occurrences.size() == want.size());
    for (size_t i = 0; i < want.size() && i < m.occurrences.size(); ++i) {
        CHECK(m.occurrences[i].bar == want[i].first);
        CHECK(m.occurrences[i].relation() == want[i].second);
        CHECK(m.occurrences[i].exact);
    }
    // All the notes are used by that one motif: no second one.
    CHECK(motifs.size() == 1);
    // Transformations combined: the inversion augmented and moved up a fifth, and a free variant (same contour and
    // rhythm, other intervals).
    auto piece = themePiece();
    piece.push_back({r(16)});
    piece.push_back({n(67, 8), n(65, 4), n(63, 4)});  // inversion at +7, augmented: G4 h F4 q Eb4 q | G4 h C4 h
    piece.push_back({n(67, 8), n(60, 8)});
    piece.push_back({r(16)});
    piece.push_back({n(60, 4), n(61, 2), n(65, 2), n(62, 4), n(72, 4)});  // +1 +4 -3 +10: the contour only
    const auto more = dn::music::motifsOf(scoreOf(xmlOf(4, 4, 4, piece)));
    CHECK(!more.empty() && more[0].occurrences.size() == 9);
    if (!more.empty() && more[0].occurrences.size() == 9) {
        CHECK(more[0].occurrences[7].relation() == "inversion, augmentation x2 at +7");
        CHECK(more[0].occurrences[8].relation() == "variant" && !more[0].occurrences[8].exact);
    }
    // The motif line names what it found.
    const std::string t = dn::music::motifText(s, m);
    std::printf("  %s\n", t.c_str());
    CHECK(t.find("1 theme, 1 transposition, 1 inversion, 1 retrograde, 1 retrograde inversion, 1 augmentation, 1 diminution") != std::string::npos);
}

TEST(music_64b_3_aba_rondo_form)
{
    const Score aba = scoreOf(xmlOf(4, 4, 2, sections("ABA")));
    CHECK(aba.bars.size() == 12);
    const auto st = dn::music::analyse(aba);
    std::printf("  ABA: %s; %s\n", labels(st.form).c_str(), st.form.kind.c_str());
    CHECK(labels(st.form) == "A(1-4) B(5-8) A(9-12)");
    CHECK(st.form.kind == "ternary (ABA)");
    CHECK(st.form.sections.size() == 3 && st.form.sections[2].returnOf == 0 && near(st.form.sections[2].similarity, 1));
    // Bars: A's four bars a b c d, B's e f g h, then a b c d again.
    std::string bars;
    for (const auto& l : st.form.barLabels) bars += l;
    CHECK(bars == "abcdefghabcd");
    // Phrases break where the half rest and the quarter rest end A and B.
    bool at16 = false, at32 = false;
    for (const auto& p : st.phrases) at16 = at16 || near(p.start, 16), at32 = at32 || near(p.start, 32);
    CHECK(at16 && at32);
    // A changed return: the second A transposed up a tone is A'.
    auto moved = sections("AB");
    for (int k = 0; k < 4; ++k) {
        auto bar = barsA(k);
        for (N& x : bar)
            for (int& p : x.pitches) p += 2;
        moved.push_back(bar);
    }
    const auto st2 = dn::music::analyse(scoreOf(xmlOf(4, 4, 2, moved)));
    CHECK(labels(st2.form) == "A(1-4) B(5-8) A'(9-12)" && st2.form.kind == "ternary (ABA)");
    // Rondo: A B A C A.
    const auto st3 = dn::music::analyse(scoreOf(xmlOf(4, 4, 2, sections("ABACA"))));
    std::printf("  ABACA: %s; %s\n", labels(st3.form).c_str(), st3.form.kind.c_str());
    CHECK(labels(st3.form) == "A(1-4) B(5-8) A(9-12) C(13-16) A(17-20)" && st3.form.kind == "rondo (ABACA)");
    // Binary and through-composed.
    CHECK(dn::music::analyse(scoreOf(xmlOf(4, 4, 2, sections("AB")))).form.kind != "ternary (ABA)");
}

TEST(music_64b_4_interval_ratios_by_hand)
{
    // One line: C4 E4 G4 C5 | G4 h D4 q C3 q | (C4 E4 G4) h C5 h. The chord's top note G4 is the line's.
    const Score s = scoreOf(xmlOf(4, 4, 1, {{n(60, 1), n(64, 1), n(67, 1), n(72, 1)}, {n(67, 2), n(62, 1), n(48, 1)}, {chord({60, 64, 67}, 2), n(72, 2)}}));
    const auto st = dn::music::intervalsOf(s);
    // By hand, melodic: +4 M3, +3 m3, +5 P4, -5 P4, -5 P4, -14 (an octave and M2: M2), +19 (an octave and P5: P5), +5 P4.
    CHECK(st.melodicTotal == 8);
    CHECK(st.melodic[4].count == 1 && st.melodic[3].count == 1 && st.melodic[5].count == 4 && st.melodic[2].count == 1 && st.melodic[7].count == 1);
    int other = 0;
    for (int i : {0, 1, 6, 8, 9, 10, 11, 12}) other += st.melodic[size_t(i)].count;
    CHECK(other == 0);
    CHECK(near(st.melodic[5].share, 0.5));
    // Harmonic: the chord's three pairs: C-E M3 5:4, C-G P5 3:2, E-G m3 6:5.
    CHECK(st.harmonicTotal == 3 && st.harmonic[4].count == 1 && st.harmonic[7].count == 1 && st.harmonic[3].count == 1);
    // The ratios.
    CHECK(std::string(dn::music::intervalRatio(12)) == "2:1" && std::string(dn::music::intervalRatio(7)) == "3:2" &&
          std::string(dn::music::intervalRatio(5)) == "4:3" && std::string(dn::music::intervalRatio(4)) == "5:4" &&
          std::string(dn::music::intervalRatio(19)) == "3:2" && std::string(dn::music::intervalRatio(24)) == "2:1" &&
          std::string(dn::music::intervalRatio(-7)) == "3:2" && std::string(dn::music::intervalName(6)) == "TT");
    CHECK(near(dn::music::intervalRatioValue(7), 1.5) && near(dn::music::intervalRatioValue(5), 4.0 / 3) && near(dn::music::intervalRatioValue(12), 2));
    // The node: both together, 4:3 four times and 3:2 twice; melodic only.
    using namespace dn::nodes;
    dn::Document doc;
    Score kept = s;
    kept.name = "iv";
    dn::music::keepScore(doc, kept, "t");
    Graph g;
    const NodeId rd = g.add("music.read"), iv = g.add("music.intervals");
    g.setValue(rd, "Name", Data{Value::text("iv")});
    CHECK(g.connect(rd, "Events", iv, "Events"));
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &doc;
    ev.runAll(ctx);
    const NodeState* sn = g.state(iv);
    const NodeKind* kd = g.kindOf(iv);
    CHECK(sn && sn->error.empty());
    if (!sn || !sn->error.empty()) return;
    const Data& ratio = sn->outputs[size_t(kd->outputIndex("Ratio"))];
    const Data& count = sn->outputs[size_t(kd->outputIndex("Count"))];
    CHECK(ratio.size() == 13 && count.size() == 13 && *ratio[5].asText() == "4:3" && *count[5].asInteger() == 4 && *count[7].asInteger() == 2 &&
          *count[4].asInteger() == 2 && *count[3].asInteger() == 2 && *count[2].asInteger() == 1);
    g.setValue(iv, "Kind", Data{Value::text("melodic")});
    ev.runAll(ctx);
    CHECK(*g.state(iv)->outputs[size_t(kd->outputIndex("Count"))][7].asInteger() == 1);
    g.setValue(iv, "Kind", Data{Value::text("sideways")});
    ev.runAll(ctx);
    CHECK(g.state(iv)->error.find("melodic, harmonic or both") != std::string::npos);
}

TEST(music_64b_5_density_peak)
{
    // Bar 1 two halves, bar 2 sixteen sixteenths over two octaves (the dense spot), bar 3 four quarters, bar 4 a whole.
    std::vector<N> dense;
    for (int k = 0; k < 16; ++k) dense.push_back(n(60 + (k * 3) % 25, 1));
    const Score s = scoreOf(xmlOf(4, 4, 4, {{n(60, 8), n(64, 8)}, dense, {n(60, 4), n(62, 4), n(64, 4), n(65, 4)}, {n(67, 16)}}));
    const auto w = dn::music::densityOf(s);
    CHECK(w.size() == 4 && dn::music::densityPeak(w) == 1);
    CHECK(near(w[0].density, 0.5) && near(w[1].density, 4) && near(w[2].density, 1) && near(w[3].density, 0.25));
    int lo = 127, hi = 0;
    for (int k = 0; k < 16; ++k) lo = std::min(lo, 60 + (k * 3) % 25), hi = std::max(hi, 60 + (k * 3) % 25);
    CHECK(w[1].low == lo && w[1].high == hi && w[1].range() == hi - lo && near(w[1].velocity, 90));
    // Per beat: the peak inside bar 2 (beats 4..7).
    const auto beats = dn::music::densityOf(s, 1);
    const int pk = dn::music::densityPeak(beats);
    CHECK(beats.size() == 16 && pk >= 4 && pk <= 7 && near(beats[size_t(pk)].density, 4));
    // The node's curve peaks over bar 2: its highest point at x = 6 (bar 2's middle), y = 4 x Height.
    using namespace dn::nodes;
    dn::Document doc;
    Score kept = s;
    kept.name = "dense";
    dn::music::keepScore(doc, kept, "t");
    Graph g;
    const NodeId rd = g.add("music.read"), dn_ = g.add("music.density");
    g.setValue(rd, "Name", Data{Value::text("dense")});
    g.setValue(dn_, "Height", Data{Value::number(2)});
    CHECK(g.connect(rd, "Events", dn_, "Events") && g.connect(rd, "Bars", dn_, "Bars"));
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &doc;
    ev.runAll(ctx);
    const NodeState* sn = g.state(dn_);
    const NodeKind* kd = g.kindOf(dn_);
    CHECK(sn && sn->error.empty());
    if (!sn || !sn->error.empty()) return;
    const Data& curve = sn->outputs[size_t(kd->outputIndex("Curve"))];
    const auto* pc = curve.empty() ? nullptr : ON_PolylineCurve::Cast(attr::bareGeometry(*curve[0].asGeometry()).get());
    CHECK(pc && pc->PointCount() == 4);
    if (pc && pc->PointCount() == 4) {
        int top = 0;
        for (int i = 1; i < 4; ++i)
            if (pc->m_pline[i].y > pc->m_pline[top].y) top = i;
        CHECK(top == 1 && near(pc->m_pline[1].x, 6) && near(pc->m_pline[1].y, 8));
    }
    CHECK(*sn->outputs[size_t(kd->outputIndex("Peak"))][0].asInteger() == 2);
}

TEST(music_64b_6_bwv846_summary)
{
    const Score s = bwv846();
    CHECK(s.bars.size() == 4 && s.noteCount() == 64);
    const auto st = dn::music::analyse(s);
    const std::string text = dn::music::structureText(s, st);
    std::printf("%s", text.c_str());
    // Harmony: one chord a bar, C | Dm7/C | G7/B | C.
    std::vector<std::string> names;
    for (const auto& c : st.chords)
        if (c.pcs) names.push_back(c.name);
    CHECK(names == (std::vector<std::string>{"C", "Dm7/C", "G7/B", "C"}));
    CHECK(near(st.chordsPerBar, 1));
    CHECK(text.find("Harmony: C | Dm7/C | G7/B | C - 1 chord a bar") != std::string::npos);
    // The arpeggio figure: six sixteenths rising through the chord, twice a bar: theme, 3 repeats (bars 1 and 4), and the
    // other bars' figures as variants (same contour and rhythm, other chord).
    CHECK(!st.motifs.empty());
    if (!st.motifs.empty()) {
        const auto& m = st.motifs[0];
        CHECK(m.length == 6 && m.occurrences.size() == 8 && m.contour == "++-++" && near(m.period, 2));
        CHECK(m.shape == "rising broken chord (arpeggio)");
        int exact = 0;
        for (const auto& o : m.occurrences) exact += o.exact;
        CHECK(exact == 4 && m.occurrences[0].bar == 1 && m.occurrences[0].voice == 1);
        CHECK(text.find("M1: 6 notes, rising broken chord (arpeggio), contour ++-++, 6 sixteenths; 8 statements in part 1 voice 1, every 2 beats (2 a bar): "
                        "1 theme, 3 repeats, 4 variants") != std::string::npos);
    }
    // One phrase, closing on a V7-I cadence; one section; bar 4 brings bar 1 back.
    CHECK(st.phrases.size() == 1 && st.phrases[0].ending == "end, cadence V7-I" && st.phrases[0].barTo == 4);
    CHECK(st.form.kind == "one section" && st.form.barLabels == (std::vector<std::string>{"a", "b", "c", "a"}));
    CHECK(text.find("bar 4 brings back bar 1") != std::string::npos);
    // Metre and bars.
    CHECK(text.find("Metre: 4/4 (simple quadruple)") != std::string::npos && text.find("16 notes a bar on average (4 a beat)") != std::string::npos);
    // The JSON parses and carries the same.
    for (const char* what : {"summary", "motifs", "form"}) {
        std::string why;
        const auto j = dn::json::parse(dn::music::structureJson(s, st, what), &why);
        CHECK(j && j->isObject());
        if (!j) continue;
        if (std::string(what) == "summary") {
            CHECK(j->str("harmonic_rhythm") == "1 chord a bar" && j->get("motifs") && j->get("motifs")->items.size() == st.motifs.size());
            CHECK(j->get("form") && j->get("form")->str("kind") == "one section" && j->get("density"));
        } else if (std::string(what) == "motifs") {
            const auto* ms = j->get("motifs");
            CHECK(ms && !ms->items.empty() && ms->items[0].get("occurrences") && ms->items[0].get("occurrences")->items.size() == 8);
        } else {
            CHECK(j->get("form") && j->get("form")->get("phrases") && j->get("form")->get("sections")->items.size() == 1);
        }
    }
}

TEST(music_64b_7_fugue_entries)
{
    // Subject (voice 1, bar 1): C4 q G4 q F4 e E4 e D4 q; answer a fifth up in voice 2, bar 2, against a countersubject;
    // the subject again in voice 1, bar 3, over a held note. 4/4, divisions 2.
    const std::vector<std::vector<N>> m = {
        {n(60, 2), n(67, 2), n(65, 1), n(64, 1), n(62, 2), r(8, 2)},
        {n(64, 4), n(65, 4), n(67, 2, 2), n(74, 2, 2), n(72, 1, 2), n(71, 1, 2), n(69, 2, 2)},
        {n(60, 2), n(67, 2), n(65, 1), n(64, 1), n(62, 2), n(76, 8, 2)},
    };
    const Score s = scoreOf(xmlOf(4, 4, 2, m));
    const auto st = dn::music::analyse(s);
    std::printf("  %s; %zu entries\n", st.form.kind.c_str(), st.form.entries.size());
    CHECK(st.form.entries.size() == 3 && st.form.kind.find("fugue (3 subject entries)") != std::string::npos);
    if (st.form.entries.size() == 3) {
        CHECK(st.form.entries[0].voice == 1 && st.form.entries[0].bar == 1 && st.form.entries[0].transpose == 0);
        CHECK(st.form.entries[1].voice == 2 && st.form.entries[1].bar == 2 && st.form.entries[1].transpose == 7 && !st.form.entries[1].tonal);
        CHECK(st.form.entries[2].voice == 1 && st.form.entries[2].bar == 3);
    }
    // No fugue in one line, nor in the prelude.
    CHECK(dn::music::analyse(scoreOf(xmlOf(4, 4, 2, sections("ABA")))).form.entries.empty());
    CHECK(dn::music::analyse(bwv846()).form.entries.empty());
}

TEST(music_64b_8_nodes_on_bwv846)
{
    using namespace dn::nodes;
    dn::Document doc;
    dn::music::keepScore(doc, bwv846(), "ReadMusic");
    Graph g;
    const NodeId rd = g.add("music.read");
    g.setValue(rd, "Name", Data{Value::text("bwv846")});
    const char* const kinds[] = {"music.bars", "music.phrases", "music.motifs", "music.intervals", "music.density", "music.form", "music.summary"};
    std::vector<NodeId> ids;
    for (const char* k : kinds) {
        const NodeId id = g.add(k);
        CHECK(id != 0);
        ids.push_back(id);
        CHECK(g.connect(rd, "Events", id, "Events"));
        if (std::string(k) != "music.intervals") CHECK(g.connect(rd, "Bars", id, "Bars"));
    }
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &doc;
    ev.runAll(ctx);
    auto output = [&](NodeId id, const char* port) -> const Data* {
        const NodeState* st = g.state(id);
        const int o = g.kindOf(id)->outputIndex(port);
        if (st && !st->error.empty()) std::printf("    %s\n", st->error.c_str());
        return st && st->error.empty() && o >= 0 ? &st->outputs[size_t(o)] : nullptr;
    };
    // Bars: 16 notes in each, strong beats 0 and 2, one chord each.
    const Data* notes = output(ids[0], "Notes");
    const Data* chords = output(ids[0], "Chords");
    const Data* strong = output(ids[0], "Strong");
    CHECK(notes && notes->size() == 4 && *(*notes)[0].asInteger() == 16 && *(*notes)[3].asInteger() == 16);
    CHECK(chords && chords->size() == 4 && *(*chords)[1].asText() == "Dm7/C" && *(*chords)[2].asText() == "G7/B");
    CHECK(strong && *(*strong)[0].asText() == "0 2");
    // Phrases: one.
    const Data* pc = output(ids[1], "Count");
    CHECK(pc && *(*pc)[0].asInteger() == 1);
    // Motifs: marks are polylines through (start, pitch), the first the theme.
    const Data* marks = output(ids[2], "Marks");
    const Data* rel = output(ids[2], "Relation");
    const Data* mot = output(ids[2], "Motif");
    CHECK(marks && rel && mot && marks->size() == rel->size() && marks->size() >= 8 && *(*rel)[0].asText() == "theme" && *(*mot)[7].asInteger() == 1);
    if (marks && !marks->empty()) {
        const auto* pl = ON_PolylineCurve::Cast(attr::bareGeometry(*(*marks)[0].asGeometry()).get());
        CHECK(pl && pl->PointCount() == 6 && near(pl->m_pline[0].x, 0.5) && near(pl->m_pline[0].y, 67) && near(pl->m_pline[5].y, 76));
        const auto a = attr::attributesOf(*(*marks)[0].asGeometry());
        CHECK(a && a->find("relation") && a->find("relation")->txt[0] == "theme" && a->find("motif")->ints[0] == 1);
    }
    // Intervals: the arpeggio's fourths are the most (P4 4:3).
    const Data* cnt = output(ids[3], "Count");
    if (cnt && cnt->size() == 13) {
        long long best = 0;
        int at = 0;
        for (int i = 0; i < 13; ++i)
            if (*(*cnt)[size_t(i)].asInteger() > best) best = *(*cnt)[size_t(i)].asInteger(), at = i;
        CHECK(at == 5);
    } else {
        CHECK(false);
    }
    // Density: even, 4 a beat.
    const Data* den = output(ids[4], "Density");
    CHECK(den && den->size() == 4 && near(*(*den)[2].asNumber(), 4));
    // Form and summary.
    const Data* kind = output(ids[5], "Kind");
    const Data* bl = output(ids[5], "Bar Labels");
    CHECK(kind && *(*kind)[0].asText() == "one section" && bl && bl->size() == 4 && *(*bl)[3].asText() == "a");
    const Data* sum = output(ids[6], "Summary");
    CHECK(sum && sum->size() == 1 && sum->front().asText()->find("1 chord a bar") != std::string::npos);
    // Filtered events (Music Events: only the upper voice) still analyse; without Bars a warning and 4/4.
    const NodeId filt = g.add("music.events"), mo2 = g.add("music.motifs");
    CHECK(g.connect(rd, "Events", filt, "Events") && g.connect(filt, "Events", mo2, "Events"));
    g.setValue(filt, "Voice", Data{Value::integer(1)});
    ev.runAll(ctx);
    const Data* c2 = output(mo2, "Count");
    CHECK(c2 && *(*c2)[0].asInteger() == 1 && !g.state(mo2)->warnings.empty());
    // Bad inputs said plainly.
    const NodeId bad = g.add("music.form");
    g.setValue(bad, "Similarity", Data{Value::number(0)});
    CHECK(g.connect(rd, "Events", bad, "Events"));
    ev.runAll(ctx);
    CHECK(g.state(bad)->error.find("Similarity") != std::string::npos);
    const NodeId none = g.add("music.density");
    ev.runAll(ctx);
    CHECK(!g.state(none)->error.empty() || g.state(none)->outputs.empty() || g.state(none)->outputs[0].empty());
}

TEST(music_64b_9_odd_scores_do_not_break)
{
    // Empty, one note, all rests, and random scores: every analysis runs and the text comes out.
    Score empty;
    auto st = dn::music::analyse(empty);
    CHECK(!dn::music::structureText(empty, st).empty());
    const Score one = scoreOf(xmlOf(4, 4, 1, {{n(60, 4)}}));
    st = dn::music::analyse(one);
    CHECK(st.motifs.empty() && st.phrases.size() == 1 && st.form.kind == "one section");
    const Score rests = scoreOf(xmlOf(3, 4, 1, {{r(3)}, {r(3)}}));
    st = dn::music::analyse(rests);
    CHECK(st.form.barLabels.size() == 2 && st.chordsPerBar == 0);
    std::mt19937 rng(64);
    for (int trial = 0; trial < 60; ++trial) {
        const int beats = 2 + int(rng() % 6), type = (rng() % 2) ? 4 : 8;
        std::vector<std::vector<N>> ms;
        const int bars = 1 + int(rng() % 12);
        for (int b = 0; b < bars; ++b) {
            std::vector<N> bar;
            const int total = beats * (type == 4 ? 4 : 2);  // divisions 4: a sixteenth is 1
            for (int voice = 1; voice <= 2; ++voice) {
                int left = total;
                while (left > 0) {
                    const int d = std::min(left, 1 + int(rng() % 6));
                    if (rng() % 5 == 0) bar.push_back(r(d, voice));
                    else if (rng() % 4 == 0) bar.push_back(chord({48 + int(rng() % 30), 60 + int(rng() % 20)}, d, voice));
                    else bar.push_back(n(48 + int(rng() % 36), d, voice));
                    left -= d;
                }
            }
            ms.push_back(bar);
        }
        const Score s = scoreOf(xmlOf(beats, type, 4, ms));
        st = dn::music::analyse(s);
        const std::string text = dn::music::structureText(s, st);
        CHECK(!text.empty() && dn::json::parse(dn::music::structureJson(s, st, "summary")).has_value());
        // Phrases cover the piece without gaps.
        for (size_t i = 1; i < st.phrases.size(); ++i) CHECK(near(st.phrases[i].start, st.phrases[i - 1].end));
        // Sections cover every bar once.
        int covered = 0;
        for (const auto& sec : st.form.sections) covered += sec.barTo - sec.barFrom + 1;
        CHECK(covered == int(s.bars.size()));
    }
}

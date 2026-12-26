// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 64B (docs/commands/batch64_music_space.md, "64B 分析节点"): a score's structure read from card 64A's event list
// (core/Music.h): meter and strong beats, bars, chords, phrases, motifs and their variants, interval ratios, density, form;
// all rolled up into one structure summary (text and JSON) for the music nodes (core/nodes/KindsMusicAnalysis.cpp) and
// MCP's read_music op=summary|motifs|form. No Qt here.
//
// Every rule is written out where it is applied (MusicAnalysis.cpp) and in the doc's "64B 完成"; they use the published
// basics of music theory only (metre, cadences, motivic transformations, just-intonation ratios, sectional forms). They
// aim to be explainable, not perfect.

#include <string>
#include <vector>

#include "core/Music.h"

namespace dn::music {

// ---- metre
// A time signature's big beats. Numerators 2, 3 and 4 are simple (one big beat a 1/denominator unit); 6, 9, 12 (any
// multiple of 3 above 3) compound (big beats of three units: 6/8 two big beats of a dotted quarter); others in twos with
// a three at the end when odd (5 = 2+3, 7 = 2+2+3). Weights: 3 the downbeat, 2 the middle of a four-beat bar (4/4's third
// beat, 12/8's third big beat) and every group start of an irregular metre, 1 the other big beats.
struct Meter {
    int numerator = 4, denominator = 4;
    bool compound = false, irregular = false;
    std::vector<int> groups;      // units (1/denominator) in each big beat
    std::vector<double> beats;    // big-beat starts, quarter notes from the bar line
    std::vector<int> weights;     // one per big beat: 3 strong, 2 medium, 1 weak
    double unit = 1;              // quarter notes in one 1/denominator unit
    double length() const;        // the full bar, in quarter notes
    std::string name() const;     // "6/8 (compound duple)"
};
Meter meterOf(int numerator, int denominator);
// Where a position falls (quarter notes from the bar line; a bar shorter than its metre is a pickup and counts from its
// end): the 1-based big beat holding it, and its weight when it is on that big beat's start (0 between big beats).
int bigBeatAt(const Meter& m, double beatInBar, double barLength);
int accentAt(const Meter& m, double beatInBar, double barLength);

// ---- lines: one melodic line per part and voice, a chord's top note standing for it; split into segments at silences
struct Line {
    int part = 1, voice = 1;
    std::vector<int> notes;       // indices into Score::events, in time order
    std::vector<int> segment;     // per note: a new segment after every gap (a rest in this line)
    double meanPitch = 0;
};
std::vector<Line> linesOf(const Score& s);

// ---- keys, passing notes, the melody (card 77J, finishing 64B)
// The keys in force: the written ones when the score marks a change, else read from the notes (each bar with its
// neighbours against the 24 major and minor key profiles; a change needs a clearly better fit two bars running).
std::vector<KeyChange> keysOf(const Score& s);
// Per event: a short passing or neighbour note (by step in and out, off the big beat) left out of the chords.
std::vector<bool> passingNotes(const Score& s);
// The melody among `lines` (the index; -1 none): the line that moves most by step with varied rhythm, height a tie-break,
// broken-chord figures counted against; not always the top line.
int melodyIndex(const std::vector<Line>& lines, const Score& s);

// ---- bars and chords
struct Chord {
    double start = 0, end = 0;
    int bar = 1;
    int pcs = 0;                  // pitch classes sounding, bit 0 = C
    int bass = -1;                // the lowest MIDI note at its start
    int root = -1;                // pitch class; -1 nothing sounding
    std::string quality;          // "" major, "m", "dim", "aug", "7", "maj7", "m7", "m7b5", "dim7", "sus4", "note"
    std::string name;             // "Dm7/C"; "-" for silence
};
// Harmony windows are big beats; a window joins the chord before it when one's pitch classes hold the other's (the chord
// then takes the larger set); names come from the best-fitting chord template (root, third, fifth, seventh). Card 77J:
// passing and neighbour notes (passingNotes) are left out where other notes sound; names are spelled in the key in force
// (keysOf).
std::vector<Chord> chordsOf(const Score& s);

struct BarInfo {
    int bar = 1;
    double start = 0, length = 4;
    Meter meter;
    int notes = 0;                // notes starting in it (each note of a chord)
    int onsets = 0;               // distinct starting times
    int rests = 0;
    double density = 0;           // notes a quarter note
    std::vector<double> strong;   // big-beat starts with weight >= 2 (quarter notes from the bar line)
    std::vector<std::string> chords;  // the chords starting in it
};
std::vector<BarInfo> barsOf(const Score& s, const std::vector<Chord>& chords);

// ---- phrases
struct Phrase {
    double start = 0, end = 0;
    int barFrom = 1, barTo = 1;
    std::string ending;           // "rest", "long note", "cadence V7-I", "cadence IV-I", "end", "end, cadence V7-I"
};
// Breaks, strongest first: a silence of the whole texture of half a beat or more (3); a rest of at least a big beat in
// the melody (the highest line among those with at least a quarter as many notes as the busiest) (2); an authentic or
// plagal cadence, the break after its tonic chord (2); a long melody note, at least twice the median length and a big
// beat (1). Breaks within half a beat merge; one closer than `minBars` bars to a break already taken is dropped.
std::vector<Phrase> phrasesOf(const Score& s, const std::vector<Chord>& chords, double minBars = 2);

// ---- motifs
struct MotifOccurrence {
    int part = 1, voice = 1;
    std::vector<int> events;      // indices into Score::events
    double start = 0, end = 0;
    int bar = 1;
    double beat = 0;
    bool theme = false;           // the first statement, the others are named against it
    bool exact = true;            // its intervals follow the theme's (else only its contour does: a free variant)
    bool inversion = false, retrograde = false;
    double scale = 1;             // durations against the theme: 2 augmentation, 0.5 diminution
    int transpose = 0;            // semitones against the theme (after inversion / retrograde)
    std::string relation() const; // "theme", "repeat", "transposition +5", "inversion", "retrograde inversion, augmentation x2" ...
};
struct Motif {
    int id = 1;
    int length = 0;               // notes
    std::vector<int> intervals;   // the theme's, semitones
    std::vector<double> durations;  // the theme's, quarter notes
    std::string contour;          // "++-++" (0 a repeated note)
    std::string shape;            // "rising broken chord (arpeggio)", "falling scale", ...
    double period = 0;            // the usual time between statements (quarter notes), 0 when they do not recur evenly
    std::vector<MotifOccurrence> occurrences;  // in time order; occurrences[i].theme for the first
};
// Windows of minNotes..maxNotes consecutive notes of one line, not across a rest. Two windows are one pattern when
// some transformation (as written, inversion, retrograde, retrograde inversion; with durations scaled by 1/4..4) maps
// the one's intervals and rhythm onto the other's (exact), or only its up / down contour with the same rhythm (a free
// variant). A pattern is a motif when at least two statements match exactly; the motif covering the most notes (statements
// x length, the longer on a tie) is taken first, its notes are then used up, and so on, at most `most` motifs.
struct MotifOptions {
    int minNotes = 4, maxNotes = 8, most = 8;
};
std::vector<Motif> motifsOf(const Score& s, const MotifOptions& o = {});

// ---- intervals and ratios
// Interval classes by semitones within an octave (larger ones reduced by octaves; whole octaves are the octave), each with
// its just-intonation frequency ratio: unison 1:1, m2 16:15, M2 9:8, m3 6:5, M3 5:4, P4 4:3, tritone 45:32, P5 3:2, m6 8:5,
// M6 5:3, m7 16:9, M7 15:8, octave 2:1.
const char* intervalName(int semitones);   // "P5"
const char* intervalRatio(int semitones);  // "3:2"
double intervalRatioValue(int semitones);  // 1.5
struct IntervalCount {
    int semitones = 0;            // 0..12
    int count = 0;
    double share = 0;             // of all counted
};
struct IntervalStats {
    std::vector<IntervalCount> melodic, harmonic;  // 13 each (0..12), in order
    int melodicTotal = 0, harmonicTotal = 0;
};
// Melodic: consecutive notes of each line (across its rests). Harmonic: every pair of notes starting together.
IntervalStats intervalsOf(const Score& s);

// ---- density
struct DensityWindow {
    double start = 0, end = 0;
    int bar = 1;
    int notes = 0;                // notes starting in it
    double density = 0;           // notes a quarter note
    int low = -1, high = -1;      // lowest and highest note sounding in it
    double velocity = 0;          // mean velocity of the notes starting in it
    int range() const { return high >= 0 ? high - low : 0; }
};
// Per bar (`step` 0) or per `step` quarter notes.
std::vector<DensityWindow> densityOf(const Score& s, double step = 0);
int densityPeak(const std::vector<DensityWindow>& w);  // the window with the most notes a beat (the first on a tie), -1 none

// ---- form
struct Section {
    std::string label;            // "A", "B", "A'"
    int barFrom = 1, barTo = 1;
    double start = 0, end = 0;
    int returnOf = -1;            // the earlier section it brings back, -1 new material
    double similarity = 0;        // to that section
    bool melodyOnly = false;      // 2026-12-23: it brings that section's melody back over a changed accompaniment
    // 2026-12-23: how intense it is (map::measureSections): 0..1, and the measures behind it.
    double intensity = 0, density = 0, loudness = 0, texture = 0;
    int high = -1;                // the pitch nine tenths of its notes stay at or under; -1 no notes
    std::string role;             // entrance, development, climax, return (map::assignRoles)
};
struct FugueEntry {
    int part = 1, voice = 1;
    double start = 0;
    int bar = 1;
    int transpose = 0;            // semitones from the subject
    bool tonal = false;           // one interval changed by up to 2 semitones (a tonal answer)
};
struct Form {
    std::vector<std::string> barLabels;  // material per bar: "a", "b", "a'" ...
    std::vector<Section> sections;
    std::string letters;          // "A B A'"
    std::string kind;             // "ternary (ABA)", "rondo (ABACA)", "binary (AB)", "strophic", "through-composed", "one section", "fugue"
    std::vector<FugueEntry> entries;
    std::vector<std::string> notes;  // "bar 4 brings back bar 1" ...
    // 2026-12-23
    int returnBars = 2;           // the shortest stretch of bars counted as a return (Min Bars, or more: see below)
    double alike = 0;             // the share of pairs of bars alike by themselves (their neighbours are not): chance
    std::vector<std::string> intensityBy;  // the measures the sections' intensity comes from ("density", "register" ...)
    std::string climax;           // how the climax was decided, a sentence
};
// Two bars hold the same material when their notes (place in the bar, length, pitch; as written or moved so their lowest
// or highest notes meet) match at least `similar` (2 x matches / all notes), or (2026-12-23) when the melody's line alone
// does, as written or moved by octaves: a return over a changed accompaniment. Reading from the start, at each bar the
// longest stretch of bars that repeats earlier bars is a return, when it is long enough: `minRun` bars at least, and
// (2026-12-23) long enough that chance does not explain it. In a piece whose bars are often alike (one rhythm
// throughout) two alike bars in a row turn up by chance: with p the share of pairs of bars that are alike by themselves
// (the pairs before and after them are not: those inside a longer repeat are that repeat) and N the pairs, a return
// needs the fewest bars L with N x p^L under 1. Returns and what they bring back bound the sections (with no returns,
// the phrases do); a return that repeats inside itself is cut at its own period (four statements of a phrase are four
// sections), and a bound inside a stretch is carried to the same place in its return, so a repeat reads like the first
// time through. No section is shorter than `minRun` bars (the weaker of two bounds too close goes: a bound weighs the
// bars of the returns that end on it). A section takes the letter of the earliest section it brings back, bar by bar
// from their starts (the shorter at least half the longer), with ' when changed, moved or of another length.
// Fugue: the first line's opening notes until the second line enters (4 to 12 notes) are the subject; an entry is the
// subject's rhythm and intervals in any line at any pitch, one interval changed by up to 2 semitones allowed.
Form formOf(const Score& s, const std::vector<Phrase>& phrases, double similar = 0.75, int minRun = 2);

// ---- the structure summary
struct Structure {
    std::vector<Meter> meters;    // per time signature change
    std::vector<Chord> chords;
    std::vector<BarInfo> bars;
    std::vector<Phrase> phrases;
    std::vector<Motif> motifs;
    IntervalStats intervals;
    std::vector<DensityWindow> density;  // per bar
    Form form;
    double chordsPerBar = 0;      // the harmonic rhythm
    std::vector<KeyChange> keys;  // card 77J: keysOf
    int passing = 0;              // card 77J: passing or neighbour notes left out of the chords
    int melodyPart = 0, melodyVoice = 0;  // card 77J: the melody's line (0: none)
    bool melodyTop = true;        // it is the top line
};
Structure analyse(const Score& s);
// Lines of plain text: the score, bars, harmony, phrases, motifs, intervals, density, form.
std::string structureText(const Score& s, const Structure& st);
// JSON for MCP: `what` "summary" (everything, motif statements counted), "motifs" (every statement), "form" (sections,
// bar labels, phrases, fugue entries).
std::string structureJson(const Score& s, const Structure& st, const std::string& what);

// Card 64D: each form section's role in a spatial sequence (entrance, development, climax, return) as Form to Sequence
// (music.map_form) works it out when given the events (map::assignRoles on the sections' intensities: 2026-12-23, the
// climax is the most intense section after the first when it stands a tenth above it, else there is none). And the
// sections as map_form's text ("A 0 16; B 16 16").
std::vector<std::string> sectionRoles(const Score& s, const Form& f);
std::string sectionsText(const Form& f);

// Text of a few pieces, shared by the nodes.
std::string pitchName(int midi);              // "C4"
std::string meterText(const Meter& m);        // "6/8: 2 big beats (0, 1.5); strong 0"
std::string motifText(const Score& s, const Motif& m);  // one line

}  // namespace dn::music

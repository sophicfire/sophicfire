// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 64C (docs/commands/batch64_music_space.md, "64C 映射节点"): the arithmetic of the music-to-space mapping nodes
// (core/nodes/KindsMusicMap.cpp), kept apart from geometry so the tests can check it directly. No Qt here.
//
// Each correspondence is its own small function with its own parameters; none is a fixed recipe. The nodes read the event
// table card 64A's Read Music puts on its points (start, duration, pitch, velocity, part, voice, bar, beat) and hand the
// numbers below to geometry: where time goes (a line, a curve, a spiral, a circle, the rows of a grid), bars to bays,
// rests to openings, density to spacing, pitch to height, velocity to thickness, voices to layers, motif variations to
// transforms, form sections to a spatial sequence, intervals to whole-number ratios.
//
// Two plain-text inputs (also JSON, or a point cloud with the same attributes, which card 64B's analysis nodes can give):
//   Motif occurrences, one per line (or ';'):   start length relation [factor] [transpose]
//       "0 4 identity; 4 4 inversion; 8 4 retrograde; 12 8 augmentation 2; 20 4 transposition 0 5"
//       relation: identity, inversion, retrograde, retrograde-inversion, augmentation, diminution, transposition (several
//       joined with '+': "inversion+augmentation"); key=value words also work (factor=2 transpose=-3 motif=a).
//   Form sections, one per line (or ';'):       label start length [role]
//       "A 0 16; B 16 16; A' 32 8 return"     role: entrance, development, climax, return (left out: worked out)
//   JSON: [{"start":0,"length":4,"relation":"inversion"}, ...] and [{"label":"A","start":0,"length":16,"role":"entrance"}].
//   Card 64D: card 64B's own outputs read as they are: music.motifs' Marks (start, length, relation, factor, transpose,
//   motif on each), music.form's Sections (label, start, end) and read_music op=form's sections JSON (start, end).
// Starts and lengths are in beats (quarter notes), as the event table's.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::music::map {

// One event as the mapping reads it (a row of Read Music's table).
struct Ev {
    double start = 0, duration = 0;  // beats
    int pitch = -1;                  // MIDI number; -1 a rest
    int velocity = 0;
    int part = 1, voice = 1, bar = 1;
    double beat = 0;                 // beats from its bar line
    bool rest() const { return pitch < 0; }
};

// A number in [lo, hi] mapped onto [outLo, outHi], clamped; lo == hi gives the middle of the output.
double mapRange(double v, double lo, double hi, double outLo, double outHi);

// ---- where time goes ------------------------------------------------------------------------------------------------
enum class Layout { Line, Curve, Spiral, Circle, Grid };
bool layoutFromWord(const std::string& word, Layout& out);
struct LayoutSpec {
    Layout layout = Layout::Line;
    double beatLength = 1000;   // distance a beat takes along the line, a grid row, the curve (0 on a curve: fit the piece)
    double radius = 5000;       // the circle's radius; the spiral's radius at beat 0
    double growth = 2000;       // spiral: radius gained per turn (Archimedean)
    double beatsPerTurn = 0;    // circle, spiral: beats a full turn takes (0: the circle holds the whole piece, a spiral turn 16)
    double startAngle = 90;     // degrees from the plane's x axis where beat 0 sits
    bool clockwise = false;
    double beatsPerRow = 0;     // grid: beats a row holds (0: one bar a row)
    double rowSpacing = 2000;   // grid: from one row to the next (rows go down the plane's y)
    double length = 0;          // the piece's length in beats (a circle holding the whole piece)
};
// Where an event sits in the layout's plane (x, y), the way time runs there (tx, ty: unit), its angle (degrees) and
// radius on a circle or spiral, its grid row, the distance from the start along the way (along) and how much of the way
// it takes (span). A curve layout gives only along and span (the node finds the point on the curve).
struct Place {
    double x = 0, y = 0;
    double tx = 1, ty = 0;
    double angle = 0, radius = 0;
    int row = 0;
    double along = 0, span = 0;
};
double beatsPerTurn(const LayoutSpec& s);
Place place(const LayoutSpec& s, const Ev& e);

// ---- time signature and bars to bays --------------------------------------------------------------------------------
struct BarIn {
    double start = 0, length = 4;  // beats
    int numerator = 4, denominator = 4;
};
// pulse: the beat as it is felt (3/4: 3, 4/4: 4, 6/8: 2, 9/8: 3, 12/8: 4); beat: one bay a written beat (6/8: 6); bar.
enum class BayGroup { Pulse, Beat, Bar };
bool bayGroupFromWord(const std::string& word, BayGroup& out);
int baysInBar(int numerator, int denominator, BayGroup g);
// Which bays of a bar of n are strong: the first always (downbeat); a secondary accent half way when n is even and at
// least 4 (4/4's third beat, 12/8's third pulse), and 2/x's second; none in 3.
bool secondaryAccent(int indexInBar, int n);
struct BaySpec {
    BayGroup group = BayGroup::Pulse;
    double beatLength = 1000;   // a bay's width is its beats times this ...
    double bayWidth = 0;        // ... unless this is above 0: every bay this wide
    double downbeat = 1;        // the downbeat bay's width times this
    double secondary = 1;       // a secondary accent's bay times this
};
struct Bay {
    int bar = 1;                // 1-based
    int inBar = 0;              // 0-based place in its bar
    int count = 1;              // bays in its bar
    double start = 0, length = 0;  // beats
    double x0 = 0, x1 = 0;      // across the facade
    bool downbeat = false, secondary = false;
};
std::vector<Bay> bays(const std::vector<BarIn>& bars, const BaySpec& s);
// "4/4*2, 3/4" (a time signature, how many bars): the bars it writes. False with `why` when it does not read.
bool parseMeter(const std::string& text, std::vector<BarIn>& out, std::string& why);

// ---- notes and rests to solid and void ------------------------------------------------------------------------------
struct VoidSpec {
    bool restsAreVoid = true;   // false: notes are the voids, rests stay solid
    bool merge = true;          // voids that touch in a row become one opening
    double beatLength = 1000;
    double mullion = 0;         // each opening drawn this much narrower (half at each end), centred where it was
};
struct Opening {
    std::vector<size_t> events;  // the events it stands for
    int row = 0;
    double start = 0, length = 0;  // beats
    double x0 = 0, x1 = 0;
};
// The voids of each row (rowOf: one per event, -1 leaves the event out), in row then time order.
std::vector<Opening> openings(const std::vector<Ev>& ev, const std::vector<int>& rowOf, const VoidSpec& s);

// ---- density to spacing ---------------------------------------------------------------------------------------------
struct DensitySpec {
    double window = 0;          // beats a window takes (0: one window a bar)
    double beatLength = 1000;
    double minSpacing = 150, maxSpacing = 900;
    bool denseIsClose = true;   // false: the dense passages open out
};
struct Window {
    double start = 0, length = 0;  // beats
    int notes = 0;                 // notes starting in it
    double density = 0;            // notes a beat
    double spacing = 0;            // as laid out: the window's width over the members
    std::vector<double> members;   // across the facade
};
// The bars when `bars` is empty come from the events (a bar starts at start - beat).
std::vector<Window> densityWindows(const std::vector<Ev>& ev, const std::vector<BarIn>& bars, const DensitySpec& s);

// ---- motif variations to transforms of a base shape -----------------------------------------------------------------
struct Occurrence {
    double start = 0, length = 0;  // beats
    std::string relation = "identity";
    double factor = 0;             // augmentation / diminution (0: from the length, else 2)
    double transpose = 0;          // semitones
    std::string motif;
};
bool parseOccurrences(const std::string& text, std::vector<Occurrence>& out, std::string& why);
struct MotifOps {
    bool mirrorY = false;  // inversion: upside down (pitch turned over)
    bool mirrorX = false;  // retrograde: back to front (time reversed)
    bool scaled = false;   // augmentation (larger) or diminution (smaller)
    bool smaller = false;
    bool moveY = false;    // transposition
};
bool relationOps(const std::string& relation, MotifOps& out, std::string& why);
// Card 64D: card 64B's names for a statement ("theme", "repeat", "transposition +5", "retrograde inversion", "variant of
// the inversion", "inversion, augmentation x2 at +7") as the relations above ("identity", "transposition",
// "retrograde-inversion", "inversion", "inversion+augmentation"); the numbers in them are left to the occurrence's factor
// and transpose (64B's Marks carry both as columns). One word is returned as written. relationOps reads both kinds.
std::string relationFromAnalysis(const std::string& relation);
struct MotifSpec {
    double beatLength = 1000;
    double pitchStep = 100;      // a semitone's transposition, along the plane's y
    double baseLength = 0;       // beats the base shape stands for (0: the first identity occurrence's length)
    double factor = 2;           // augmentation when nothing else says
};
// The transform for one occurrence of a base shape whose box in the plane (plane coordinates) is [x0,x1]×[y0,y1]: turned
// over about its own middle (inversion, retrograde, both), scaled about its left middle, put at x = start · beatLength
// (its left edge), raised by transpose · pitchStep. `scale` gets the factor used.
ON_Xform motifTransform(const Occurrence& o, const MotifOps& ops, const ON_Plane& plane, double x0, double x1, double y0, double y1,
                        const MotifSpec& s, double refLength, double& scale);

// ---- form to a spatial sequence -------------------------------------------------------------------------------------
struct Section {
    std::string label;
    double start = 0, length = 0;  // beats
    std::string role;              // entrance, development, climax, return
    double intensity = -1;         // how intense (0..1 from the events, or given in any unit); -1 not known
};
bool parseSections(const std::string& text, std::vector<Section>& out, std::string& why);
bool isRole(const std::string& word);
// Fills the roles not given: the first is the entrance, the last the return, the rest development, and one climax.
// With every section's intensity known (2026-12-23) the climax is the most intense section after the first (of the
// middle ones a later one on a tie; the last only when it is above them all), and only when it is a tenth more intense
// than the first: a piece whose opening is its most intense part has no climax, and a last section that is the peak is
// the climax, not the return. Without intensities: the longest of the
// middle sections (a later one on a tie), as before. One section: entrance. `why` (when given) says how the climax was
// decided, in a sentence.
void assignRoles(std::vector<Section>& s, std::string* why = nullptr);

// 2026-12-23: how intense each section is, read from the events. Four measures: notes a beat, loudness (mean velocity
// by how long each note sounds), register (the pitch nine tenths of its notes stay at or under) and texture (notes
// sounding together, on average). Each is put on 0..1 (a share of the most among the sections; loudness of 127;
// register its place round the middle of the piece's compass, two octaves at least to the scale), and the intensity is
// the mean of the measures that differ between the sections by a tenth or more (of all four when none does: an even
// piece). A section with no notes is 0.
struct SectionMeasure {
    int notes = 0;
    double density = 0;    // notes a beat
    double loudness = 0;   // 0..127
    int high = -1;         // MIDI pitch; -1 no notes
    double texture = 0;    // notes sounding together
    double intensity = 0;  // 0..1
};
// `used` (when given) gets the measures that differ: "density", "loudness", "register", "texture".
std::vector<SectionMeasure> measureSections(const std::vector<Ev>& ev, const std::vector<Section>& s, std::vector<std::string>* used = nullptr);
// The intensities not given, filled from the events.
void fillIntensities(const std::vector<Ev>& ev, std::vector<Section>& s);
// Where each section sits between small (0) and large (1) by its intensity; empty when an intensity is not known. With
// the intensities on 0..1 (given in another unit: as shares of the largest), the least intense is 0 and the most 1 when
// they are half the scale apart or more; closer than that they stay round the middle in proportion (0.9 and 1.0 come
// out 0.4 and 0.6), so an even piece gives even sizes.
std::vector<double> intensityScale(const std::vector<Section>& s);

// ---- interval ratios to dimension ratios ----------------------------------------------------------------------------
// Just intonation's small whole-number ratio of an interval of `semitones` (0..12: 1:1, 16:15, 9:8, 6:5, 5:4, 4:3, 45:32,
// 3:2, 8:5, 5:3, 9:5, 15:8, 2:1); beyond an octave reduced into one (reduce) or with its octaves kept (2·3:2 = 3:1).
void justRatio(int semitones, bool reduce, int& p, int& q);
struct IntervalCount {
    int semitones = 0;   // as counted (reduced: 0..12)
    int p = 1, q = 1;    // the ratio p:q, p >= q
    int count = 0;
};
enum class IntervalKind { Melodic, Harmonic, Both };
bool intervalKindFromWord(const std::string& word, IntervalKind& out);
// Melodic: from one note to the next in each part and voice (a chord's top note); harmonic: within each chord, from its
// lowest note up. Most frequent first (then the smaller interval). `sequence` gets the melodic intervals in time order.
std::vector<IntervalCount> intervalCounts(const std::vector<Ev>& ev, IntervalKind kind, bool reduce, std::vector<IntervalCount>* sequence = nullptr);

}  // namespace dn::music::map

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64B: a score's structure from card 64A's event list (core/MusicAnalysis.h). The rules are written next to the code
// that applies them; docs/commands/batch64_music_space.md ("64B 完成") lists them in words.
#include "core/MusicAnalysis.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

#include "core/MusicMap.h"
#include "core/nodes/Json.h"

namespace dn::music {

namespace {

constexpr double kEps = 1e-6;
constexpr size_t kMaxMotifNotes = 40000;  // notes a line set may hold for the motif search (beyond: the first ones)
constexpr size_t kMaxFormBars = 1000;     // bars the form compares (beyond: the first ones)
constexpr size_t kSummarySections = 24;  // sections the summary lists (2026-12-23; op=form lists every one)

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

std::string pct(double share)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "%.0f%%", share * 100);
    return buf;
}

double endOf(const Event& e) { return e.start + e.duration; }

// The 0-based bar holding time t (the last bar for times past the end).
int barIndex(const Score& s, double t)
{
    if (s.bars.empty()) return 0;
    auto it = std::upper_bound(s.bars.begin(), s.bars.end(), t + kEps, [](double x, const Bar& b) { return x < b.start; });
    return std::max(0, int(it - s.bars.begin()) - 1);
}

Meter meterAtBar(const Score& s, int index)
{
    if (index < 0 || size_t(index) >= s.bars.size()) return meterOf(4, 4);
    return meterOf(s.bars[size_t(index)].numerator, s.bars[size_t(index)].denominator);
}

// The length of the big beat holding time t.
double bigBeatLength(const Score& s, double t)
{
    const int bi = barIndex(s, t);
    const Meter m = meterAtBar(s, bi);
    if (s.bars.empty()) return m.groups.front() * m.unit;
    const Bar& b = s.bars[size_t(bi)];
    const int k = bigBeatAt(m, t - b.start, b.length) - 1;
    return m.groups[size_t(std::clamp(k, 0, int(m.groups.size()) - 1))] * m.unit;
}

void keyIn(const std::vector<KeyChange>& keys, double t, int& fifths, bool& minor)
{
    fifths = 0, minor = false;
    for (const KeyChange& k : keys)
        if (k.start <= t + kEps) fifths = k.fifths, minor = k.minor;
}
void keyAt(const Score& s, double t, int& fifths, bool& minor) { keyIn(s.keys, t, fifths, minor); }

int tonicOf(int fifths, bool minor) { return (((7 * fifths) % 12 + 12) % 12 + (minor ? 9 : 0)) % 12; }

const char* const kSharps[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kFlats[] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};

double pieceEnd(const Score& s)
{
    double end = s.length;
    for (const Event& e : s.events) end = std::max(end, endOf(e));
    return end;
}

std::string scaleText(double k)
{
    static const std::pair<double, const char*> names[] = {{0.25, "1/4"}, {1.0 / 3, "1/3"}, {0.5, "1/2"}, {2.0 / 3, "2/3"},
                                                           {1.5, "3/2"},  {2, "2"},         {3, "3"},     {4, "4"}};
    for (const auto& [v, n] : names)
        if (std::abs(k - v) < 1e-3) return n;
    return num(k);
}

// A duration as a note value ("sixteenth", "dotted quarter"), or "x beats".
std::string noteValue(double d)
{
    static const std::pair<double, const char*> names[] = {{4, "whole"},        {3, "dotted half"},  {2, "half"},       {1.5, "dotted quarter"},
                                                           {1, "quarter"},      {0.75, "dotted eighth"}, {0.5, "eighth"}, {0.375, "dotted sixteenth"},
                                                           {0.25, "sixteenth"}, {0.125, "thirty-second"}};
    for (const auto& [v, n] : names)
        if (std::abs(d - v) < 1e-4) return n;
    return num(d) + " beats";
}

}  // namespace

// ==== metre ===========================================================================================================

double Meter::length() const { return std::accumulate(groups.begin(), groups.end(), 0) * unit; }

std::string Meter::name() const
{
    const size_t n = groups.size();
    const std::string count = n == 1 ? "single" : n == 2 ? "duple" : n == 3 ? "triple" : n == 4 ? "quadruple" : std::to_string(n) + "-beat";
    return std::to_string(numerator) + "/" + std::to_string(denominator) + " (" + (compound ? "compound " : irregular ? "irregular " : "simple ") + count + ")";
}

Meter meterOf(int numerator, int denominator)
{
    if (numerator < 1 || denominator < 1) numerator = 4, denominator = 4;
    Meter m;
    m.numerator = numerator;
    m.denominator = denominator;
    m.unit = 4.0 / denominator;
    if (numerator <= 4) {
        m.groups.assign(size_t(numerator), 1);  // simple: each unit a beat
    } else if (numerator % 3 == 0) {
        m.compound = true;  // 6/8, 9/8, 12/8: big beats of three units
        m.groups.assign(size_t(numerator / 3), 3);
    } else {
        m.irregular = true;  // 5 = 2+3, 7 = 2+2+3, 8 = 2+2+2+2
        int r = numerator;
        while (r > 3) {
            if (r == 4) {
                m.groups.push_back(2);
                r = 2;
                continue;
            }
            m.groups.push_back(2);
            r -= 2;
        }
        if (r > 0) m.groups.push_back(r);
    }
    double at = 0;
    for (int g : m.groups) {
        m.beats.push_back(at);
        at += g * m.unit;
    }
    m.weights.assign(m.groups.size(), m.irregular ? 2 : 1);
    m.weights[0] = 3;
    if (!m.irregular && m.groups.size() == 4) m.weights[2] = 2;
    return m;
}

namespace {
double pickupOffset(const Meter& m, double barLength)
{
    const double full = m.length();
    return barLength < full - 1e-4 && barLength > 0 ? full - barLength : 0;
}
}  // namespace

int bigBeatAt(const Meter& m, double beatInBar, double barLength)
{
    const double p = beatInBar + pickupOffset(m, barLength);
    int k = 0;
    for (size_t i = 0; i < m.beats.size(); ++i)
        if (m.beats[i] <= p + 1e-4) k = int(i);
    return k + 1;
}

int accentAt(const Meter& m, double beatInBar, double barLength)
{
    const double p = beatInBar + pickupOffset(m, barLength);
    const int k = bigBeatAt(m, beatInBar, barLength) - 1;
    return std::abs(p - m.beats[size_t(k)]) < 1e-4 ? m.weights[size_t(k)] : 0;
}

std::string meterText(const Meter& m)
{
    std::string t = m.name() + ": " + std::to_string(m.groups.size()) + (m.groups.size() == 1 ? " big beat (" : " big beats (");
    for (size_t i = 0; i < m.beats.size(); ++i) t += (i ? ", " : "") + num(m.beats[i]);
    t += ")";
    std::string medium;
    for (size_t i = 1; i < m.beats.size(); ++i)
        if (m.weights[i] == 2) medium += (medium.empty() ? "" : ", ") + num(m.beats[i]);
    t += "; strong 0";
    if (!medium.empty()) t += ", medium " + medium;
    return t;
}

std::string pitchName(int midi)
{
    if (midi < 0) return "rest";
    return std::string(kSharps[midi % 12]) + std::to_string(midi / 12 - 1);
}

// ==== lines ===========================================================================================================

std::vector<Line> linesOf(const Score& s)
{
    std::map<std::pair<int, int>, std::vector<int>> by;
    for (size_t i = 0; i < s.events.size(); ++i)
        if (!s.events[i].rest()) by[{s.events[i].part, s.events[i].voice}].push_back(int(i));
    std::vector<Line> lines;
    for (auto& [pv, idx] : by) {
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
            const Event &x = s.events[size_t(a)], &y = s.events[size_t(b)];
            if (std::abs(x.start - y.start) > kEps) return x.start < y.start;
            return x.pitch > y.pitch;
        });
        Line l;
        l.part = pv.first, l.voice = pv.second;
        double groupEnd = -1e300, sum = 0;
        int seg = 0;
        for (size_t k = 0; k < idx.size(); ++k) {
            const Event& e = s.events[size_t(idx[k])];
            if (!l.notes.empty() && std::abs(e.start - s.events[size_t(l.notes.back())].start) <= kEps) {
                groupEnd = std::max(groupEnd, endOf(e));  // a lower note of the same chord: its top note stands for it
                continue;
            }
            // Rule: a new segment after a gap (a rest of this line): motifs do not run across it.
            if (!l.notes.empty() && e.start > groupEnd + kEps) ++seg;
            l.notes.push_back(idx[k]);
            l.segment.push_back(seg);
            groupEnd = endOf(e);
            sum += e.pitch;
        }
        l.meanPitch = l.notes.empty() ? 0 : sum / double(l.notes.size());
        if (!l.notes.empty()) lines.push_back(std::move(l));
    }
    return lines;
}

// ==== keys, passing notes, the melody (card 77J, 64B) ==================================================================

namespace {

// Krumhansl-Kessler key profiles (major, minor), tonic first: how well each pitch class fits a key (published 1982).
const double kMajorProfile[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
const double kMinorProfile[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

double correlation(const double* x, const double* y)
{
    double mx = 0, my = 0;
    for (int i = 0; i < 12; ++i) mx += x[i] / 12, my += y[i] / 12;
    double sxy = 0, sxx = 0, syy = 0;
    for (int i = 0; i < 12; ++i) sxy += (x[i] - mx) * (y[i] - my), sxx += (x[i] - mx) * (x[i] - mx), syy += (y[i] - my) * (y[i] - my);
    return sxx > 0 && syy > 0 ? sxy / std::sqrt(sxx * syy) : 0;
}

// Key k: 0..11 major on that tonic, 12..23 minor. Its signature in fifths (-6..6, F# major as 6, Gb as -6 never).
int fifthsOfKey(int k)
{
    const int majorTonic = k < 12 ? k : (k - 12 + 3) % 12;  // a minor key: its relative major's signature
    int f = (majorTonic * 7) % 12;
    if (f > 6) f -= 12;
    return f;
}
int keyIndex(int fifths, bool minor) { return minor ? 12 + tonicOf(fifths, true) : tonicOf(fifths, false); }

}  // namespace

std::vector<KeyChange> keysOf(const Score& s)
{
    // Rule: the written key changes when the score marks a change (two or more); else the key read from the notes. Each
    // bar's notes (weighted by length) over a window of four bars (one before, two after) are compared with the 24 major
    // and minor key profiles; the key moves when another key fits better by 0.1 (correlation) in two bars running. The
    // written key (when there is one) is where it starts when it fits within 0.1 of the best.
    if (s.keys.size() >= 2 || s.bars.empty()) return s.keys;
    const size_t nb = s.bars.size();
    std::vector<std::array<double, 12>> hist(nb);
    for (auto& h : hist) h.fill(0);
    for (const Event& e : s.events) {
        if (e.rest()) continue;
        const int b = std::clamp(barIndex(s, e.start), 0, int(nb) - 1);
        hist[size_t(b)][size_t(e.pitch % 12)] += e.duration;
    }
    std::vector<std::array<double, 24>> fit(nb);
    for (size_t b = 0; b < nb; ++b) {
        double w[12] = {0};
        double total = 0;
        for (size_t c = b > 0 ? b - 1 : 0; c < std::min(nb, b + 3); ++c)
            for (int i = 0; i < 12; ++i) w[i] += hist[c][size_t(i)], total += hist[c][size_t(i)];
        for (int k = 0; k < 24; ++k) {
            double prof[12];
            for (int i = 0; i < 12; ++i) prof[i] = (k < 12 ? kMajorProfile : kMinorProfile)[(i - k % 12 + 12) % 12];
            fit[b][size_t(k)] = total > 0 ? correlation(w, prof) : 0;
        }
    }
    auto best = [&](size_t b) { return int(std::max_element(fit[b].begin(), fit[b].end()) - fit[b].begin()); };
    int cur = best(0);
    if (!s.keys.empty()) {
        const int written = keyIndex(s.keys[0].fifths, s.keys[0].minor);
        if (fit[0][size_t(written)] >= fit[0][size_t(cur)] - 0.1) cur = written;
    }
    std::vector<KeyChange> out;
    auto push = [&](size_t b, int k) {
        KeyChange c;
        c.start = s.bars[b].start;
        c.bar = int(b) + 1;
        c.fifths = fifthsOfKey(k);
        c.minor = k >= 12;
        out.push_back(c);
    };
    push(0, cur);
    for (size_t b = 1; b < nb; ++b) {
        const int k = best(b);
        if (k == cur || fit[b][size_t(k)] < fit[b][size_t(cur)] + 0.1) continue;
        if (b + 1 < nb && fit[b + 1][size_t(k)] < fit[b + 1][size_t(cur)] + 0.1) continue;  // two bars running
        cur = k;
        push(b, k);
    }
    return out;
}

std::vector<bool> passingNotes(const Score& s)
{
    // Rule: a note of a line is a passing or neighbour note when it is short (at most half its big beat), does not start a
    // big beat, and moves by step (1 or 2 semitones) from the note before and to the note after in the same line (same
    // direction: passing; back: neighbour). Its pitch class is left out of the chord when other notes sound there.
    std::vector<bool> out(s.events.size(), false);
    for (const Line& l : linesOf(s)) {
        for (size_t k = 1; k + 1 < l.notes.size(); ++k) {
            if (l.segment[k - 1] != l.segment[k] || l.segment[k] != l.segment[k + 1]) continue;
            const Event &a = s.events[size_t(l.notes[k - 1])], &b = s.events[size_t(l.notes[k])], &c = s.events[size_t(l.notes[k + 1])];
            const double beat = bigBeatLength(s, b.start);
            if (b.duration > beat / 2 + kEps) continue;
            const int bi = barIndex(s, b.start);
            if (!s.bars.empty()) {
                const Meter m = meterAtBar(s, bi);
                if (accentAt(m, b.start - s.bars[size_t(bi)].start, s.bars[size_t(bi)].length) > 0) continue;
            }
            const int in = b.pitch - a.pitch, outStep = c.pitch - b.pitch;
            if (std::abs(in) < 1 || std::abs(in) > 2 || std::abs(outStep) < 1 || std::abs(outStep) > 2) continue;
            out[size_t(l.notes[k])] = true;
        }
    }
    return out;
}

int melodyIndex(const std::vector<Line>& lines, const Score& s)
{
    // Rule: among the lines holding at least a quarter as many notes as the busiest, the melody scores highest on
    // 1.5 x its share of steps (1-2 semitones) + 0.5 x its variety of note lengths (distinct lengths / 4, at most 1) +
    // 1 x its height among them (0 the lowest, 1 the highest) - 1.5 x its share of notes repeating the note two before
    // (broken-chord and Alberti accompaniments). The top line wins unless a lower one sings clearly more.
    size_t most = 0;
    for (const Line& l : lines) most = std::max(most, l.notes.size());
    std::vector<int> cand;
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i].notes.size() * 4 >= most) cand.push_back(int(i));
    if (cand.empty()) return -1;
    if (cand.size() == 1) return cand[0];
    double lo = 1e300, hi = -1e300;
    for (int i : cand) lo = std::min(lo, lines[size_t(i)].meanPitch), hi = std::max(hi, lines[size_t(i)].meanPitch);
    int best = -1;
    double bestScore = -1e300;
    for (int i : cand) {
        const Line& l = lines[size_t(i)];
        int steps = 0, moves = 0, repeats = 0;
        std::set<long long> lengths;
        for (size_t k = 0; k < l.notes.size(); ++k) {
            const Event& e = s.events[size_t(l.notes[k])];
            lengths.insert(std::llround(e.duration * 96));
            if (k >= 1) {
                const int d = std::abs(e.pitch - s.events[size_t(l.notes[k - 1])].pitch);
                ++moves;
                steps += d >= 1 && d <= 2;
            }
            if (k >= 2 && e.pitch == s.events[size_t(l.notes[k - 2])].pitch && e.pitch != s.events[size_t(l.notes[k - 1])].pitch) ++repeats;
        }
        const double n = double(std::max<size_t>(1, l.notes.size()));
        const double score = 1.5 * (moves ? double(steps) / moves : 0) + 0.5 * std::min(1.0, double(lengths.size()) / 4) +
                             (hi > lo ? (l.meanPitch - lo) / (hi - lo) : 1) - 1.5 * repeats / n;
        if (score > bestScore + 1e-9) bestScore = score, best = i;
    }
    return best;
}

// ==== chords ==========================================================================================================

namespace {

struct Template {
    const char* quality;
    std::initializer_list<int> tones;
};
// Triads first (on an even fit the smaller chord wins), then sevenths.
const Template kTemplates[] = {{"", {0, 4, 7}},       {"m", {0, 3, 7}},     {"dim", {0, 3, 6}},   {"aug", {0, 4, 8}},
                               {"sus4", {0, 5, 7}},   {"7", {0, 4, 7, 10}}, {"maj7", {0, 4, 7, 11}}, {"m7", {0, 3, 7, 10}},
                               {"m7b5", {0, 3, 6, 10}}, {"dim7", {0, 3, 6, 9}}};

int bitsOf(const Template& t, int root)
{
    int m = 0;
    for (int x : t.tones) m |= 1 << ((root + x) % 12);
    return m;
}

void nameChord(Chord& c, bool flats)
{
    const char* const* names = flats ? kFlats : kSharps;
    const int n = __builtin_popcount(unsigned(c.pcs));
    if (n == 0) {
        c.root = -1, c.quality.clear(), c.name = "-";
        return;
    }
    if (n == 1) {
        c.root = __builtin_ctz(unsigned(c.pcs));
        c.quality = "note";
        c.name = names[c.root];
        return;
    }
    // Rule: every root present and every template scored 2 x shared tones - 2 x missing tones - 1 x extra tones; the best
    // wins, on a tie the root in the bass, then the earlier (smaller) template.
    int best = -1000, bestRoot = -1;
    const Template* bestT = nullptr;
    for (int root = 0; root < 12; ++root) {
        if (!(c.pcs >> root & 1)) continue;
        for (const Template& t : kTemplates) {
            const int b = bitsOf(t, root);
            const int score = 2 * __builtin_popcount(unsigned(b & c.pcs)) - 2 * __builtin_popcount(unsigned(b & ~c.pcs)) -
                              __builtin_popcount(unsigned(c.pcs & ~b));
            const bool bassRoot = c.bass >= 0 && c.bass % 12 == root;
            const bool bestBass = c.bass >= 0 && bestRoot >= 0 && c.bass % 12 == bestRoot;
            if (score > best || (score == best && bassRoot && !bestBass)) best = score, bestRoot = root, bestT = &t;
        }
    }
    c.root = bestRoot;
    c.quality = bestT->quality;
    c.name = std::string(names[bestRoot]) + c.quality;
    if (c.bass >= 0 && c.bass % 12 != bestRoot) c.name += std::string("/") + names[c.bass % 12];
}

}  // namespace

std::vector<Chord> chordsOf(const Score& s)
{
    // Harmony windows: the big beats of every bar.
    struct Win {
        double a, b;
        int bar;
        int pcs = 0, bass = 128;
    };
    std::vector<Win> wins;
    for (size_t bi = 0; bi < s.bars.size(); ++bi) {
        const Bar& bar = s.bars[bi];
        const Meter m = meterOf(bar.numerator, bar.denominator);
        const double off = pickupOffset(m, bar.length), barEnd = bar.start + bar.length;
        for (size_t k = 0; k < m.beats.size(); ++k) {
            const double a = std::max(bar.start, bar.start + m.beats[k] - off);
            const double b = std::min(barEnd, k + 1 < m.beats.size() ? bar.start + m.beats[k + 1] - off : barEnd);
            if (b - a > kEps) wins.push_back({a, b, int(bi) + 1});
        }
    }
    // Card 77J: passing and neighbour notes count only where nothing else sounds (core), so they do not turn chords into sevenths.
    const std::vector<bool> passing = passingNotes(s);
    std::vector<int> core(wins.size(), 0);
    for (size_t ei = 0; ei < s.events.size(); ++ei) {
        const Event& e = s.events[ei];
        if (e.rest()) continue;
        auto it = std::upper_bound(wins.begin(), wins.end(), e.start + kEps, [](double x, const Win& w) { return x < w.b; });
        for (; it != wins.end() && it->a < endOf(e) - kEps; ++it) {
            it->pcs |= 1 << (e.pitch % 12);
            it->bass = std::min(it->bass, e.pitch);
            if (!passing[ei]) core[size_t(it - wins.begin())] |= 1 << (e.pitch % 12);
        }
    }
    for (size_t i = 0; i < wins.size(); ++i)
        if (core[i]) wins[i].pcs = core[i];
    // Rule: a window joins the chord before it when one's pitch classes hold the other's; a silent window is a break.
    std::vector<Chord> out;
    for (const Win& w : wins) {
        if (!out.empty()) {
            Chord& c = out.back();
            const bool silent = w.pcs == 0, lastSilent = c.pcs == 0;
            const bool joins = silent ? lastSilent : !lastSilent && ((w.pcs & c.pcs) == w.pcs || (w.pcs & c.pcs) == c.pcs);
            if (joins) {
                c.end = w.b;
                c.pcs |= w.pcs;
                continue;
            }
        }
        Chord c;
        c.start = w.a, c.end = w.b, c.bar = w.bar, c.pcs = w.pcs, c.bass = w.pcs ? w.bass : -1;
        out.push_back(c);
    }
    const std::vector<KeyChange> keys = keysOf(s);  // card 77J: spelled in the key in force there (read from the notes when not written)
    for (Chord& c : out) {
        int fifths = 0;
        bool minor = false;
        keyIn(keys, c.start, fifths, minor);
        nameChord(c, fifths < 0);
    }
    return out;
}

// ==== bars ============================================================================================================

std::vector<BarInfo> barsOf(const Score& s, const std::vector<Chord>& chords)
{
    std::vector<BarInfo> out(s.bars.size());
    std::vector<std::set<long long>> onsets(s.bars.size());
    for (size_t i = 0; i < s.bars.size(); ++i) {
        const Bar& b = s.bars[i];
        BarInfo& o = out[i];
        o.bar = int(i) + 1;
        o.start = b.start, o.length = b.length;
        o.meter = meterOf(b.numerator, b.denominator);
        const double off = pickupOffset(o.meter, b.length);
        for (size_t k = 0; k < o.meter.beats.size(); ++k)
            if (o.meter.weights[k] >= 2 && o.meter.beats[k] - off > -1e-4) o.strong.push_back(o.meter.beats[k] - off);
    }
    for (const Event& e : s.events) {
        if (e.bar < 1 || size_t(e.bar) > out.size()) continue;
        BarInfo& o = out[size_t(e.bar) - 1];
        if (e.rest()) {
            ++o.rests;
            continue;
        }
        ++o.notes;
        onsets[size_t(e.bar) - 1].insert(std::llround(e.start * 960));
    }
    for (size_t i = 0; i < out.size(); ++i) {
        out[i].onsets = int(onsets[i].size());
        out[i].density = out[i].length > kEps ? out[i].notes / out[i].length : 0;
    }
    for (const Chord& c : chords)
        if (c.pcs && c.bar >= 1 && size_t(c.bar) <= out.size()) out[size_t(c.bar) - 1].chords.push_back(c.name);
    return out;
}

// ==== phrases =========================================================================================================

namespace {

// The melody (card 77J: melodyIndex, not always the highest line).
const Line* melodyOf(const std::vector<Line>& lines, const Score& s)
{
    const int i = melodyIndex(lines, s);
    return i < 0 ? nullptr : &lines[size_t(i)];
}

struct Break {
    double at;
    int strength;
    std::string kind;
};

// "V7-I" or "IV-I" when `prev` -> `cur` closes on the key's tonic (major or minor, triad or with a major seventh) from its
// dominant (major or dominant seventh) or subdominant (major or minor), `cur` arriving on a strong or medium beat.
std::string cadenceOf(const Score& s, const std::vector<KeyChange>& keys, const Chord& prev, const Chord& cur)
{
    if (prev.root < 0 || cur.root < 0) return {};
    int fifths = 0;
    bool minor = false;
    keyIn(keys, cur.start, fifths, minor);  // card 77J: the key in force there (a modulation's new tonic closes too)
    const int tonic = tonicOf(fifths, minor);
    if (cur.root != tonic || !(cur.quality.empty() || cur.quality == "m" || cur.quality == "maj7")) return {};
    const int bi = barIndex(s, cur.start);
    if (!s.bars.empty() && accentAt(meterAtBar(s, bi), cur.start - s.bars[size_t(bi)].start, s.bars[size_t(bi)].length) < 2) return {};
    if (prev.root == (tonic + 7) % 12 && (prev.quality.empty() || prev.quality == "7")) return prev.quality == "7" ? "cadence V7-I" : "cadence V-I";
    if (prev.root == (tonic + 5) % 12 && (prev.quality.empty() || prev.quality == "m")) return "cadence IV-I";
    return {};
}

}  // namespace

std::vector<Phrase> phrasesOf(const Score& s, const std::vector<Chord>& chords, double minBars)
{
    const double end = pieceEnd(s);
    const double begin = s.bars.empty() ? 0 : s.bars.front().start;
    std::vector<Break> cand;
    // 1. Silence of the whole texture, half a beat or more (strength 3).
    {
        std::vector<std::pair<double, double>> spans;
        for (const Event& e : s.events)
            if (!e.rest()) spans.push_back({e.start, endOf(e)});
        std::sort(spans.begin(), spans.end());
        double cur = -1e300;
        for (const auto& [a, b] : spans) {
            if (cur > -1e299 && a >= cur + 0.5 - kEps) cand.push_back({a, 3, "rest"});
            cur = std::max(cur, b);
        }
    }
    const std::vector<Line> lines = linesOf(s);
    if (const Line* mel = melodyOf(lines, s)) {
        std::vector<double> durs;
        for (int i : mel->notes) durs.push_back(s.events[size_t(i)].duration);
        std::vector<double> sorted = durs;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted.empty() ? 0 : sorted[sorted.size() / 2];
        for (size_t k = 0; k + 1 < mel->notes.size(); ++k) {
            const Event& e = s.events[size_t(mel->notes[k])];
            const Event& n = s.events[size_t(mel->notes[k + 1])];
            const double beatLen = bigBeatLength(s, e.start);
            // 2. A rest of at least a big beat in the melody (strength 2).
            if (n.start - endOf(e) >= beatLen - kEps) cand.push_back({n.start, 2, "rest"});
            // 4. A long melody note: at least twice the median and at least a big beat (strength 1).
            else if (e.duration >= 2 * median - kEps && e.duration >= beatLen - kEps) cand.push_back({n.start, 1, "long note"});
        }
    }
    // 3. A cadence: the break after its tonic chord (strength 2); one at the very end names the last phrase's ending.
    std::string finalCadence;
    const std::vector<KeyChange> keys = keysOf(s);
    for (size_t i = 1; i < chords.size(); ++i) {
        const std::string c = cadenceOf(s, keys, chords[i - 1], chords[i]);
        if (c.empty()) continue;
        if (chords[i].end < end - kEps) cand.push_back({chords[i].end, 2, c});
        else finalCadence = c;
    }
    // Breaks within half a beat merge (the stronger kept, the earlier on a tie).
    std::sort(cand.begin(), cand.end(), [](const Break& a, const Break& b) { return a.at < b.at; });
    std::vector<Break> merged;
    for (const Break& b : cand) {
        if (b.at <= begin + kEps || b.at >= end - kEps) continue;
        if (!merged.empty() && b.at - merged.back().at < 0.5 - kEps) {
            if (b.strength > merged.back().strength) merged.back() = b;
            continue;
        }
        merged.push_back(b);
    }
    // Strongest first; one closer than minBars bars to a break already taken (or to either end) is dropped.
    std::stable_sort(merged.begin(), merged.end(), [](const Break& a, const Break& b) { return a.strength > b.strength; });
    std::vector<Break> taken;
    for (const Break& b : merged) {
        const int bi = barIndex(s, b.at);
        const double barLen = s.bars.empty() ? 4 : s.bars[size_t(bi)].length;
        const double need = minBars * barLen - kEps;
        bool ok = b.at - begin >= need && end - b.at >= need;
        for (const Break& t : taken) ok = ok && std::abs(t.at - b.at) >= need;
        if (ok) taken.push_back(b);
    }
    std::sort(taken.begin(), taken.end(), [](const Break& a, const Break& b) { return a.at < b.at; });
    std::vector<Phrase> out;
    double from = begin;
    for (size_t i = 0; i <= taken.size(); ++i) {
        Phrase p;
        p.start = from;
        p.end = i < taken.size() ? taken[i].at : end;
        p.ending = i < taken.size() ? taken[i].kind : finalCadence.empty() ? "end" : "end, " + finalCadence;
        p.barFrom = barIndex(s, p.start) + 1;
        p.barTo = barIndex(s, p.end - kEps) + 1;
        if (p.end > p.start + kEps) out.push_back(p);
        from = p.end;
    }
    return out;
}

// ==== motifs ==========================================================================================================

namespace {

struct Window {
    int line = 0, first = 0, len = 0;
    double start = 0;
};

struct Shape {
    std::vector<int> pitches;
    std::vector<double> durs;
};

Shape shapeOf(const Score& s, const std::vector<Line>& lines, const Window& w)
{
    Shape sh;
    for (int k = 0; k < w.len; ++k) {
        const Event& e = s.events[size_t(lines[size_t(w.line)].notes[size_t(w.first + k)])];
        sh.pitches.push_back(e.pitch);
        sh.durs.push_back(e.duration);
    }
    return sh;
}

std::vector<int> intervalsOfShape(const Shape& sh)
{
    std::vector<int> I;
    for (size_t k = 1; k < sh.pitches.size(); ++k) I.push_back(sh.pitches[k] - sh.pitches[k - 1]);
    return I;
}

// Transformation t: bit 0 inversion, bit 1 retrograde. Pitches are mirrored around the first note of the original.
Shape transformed(const Shape& a, int t)
{
    Shape b = a;
    if (t & 2) {
        std::reverse(b.pitches.begin(), b.pitches.end());
        std::reverse(b.durs.begin(), b.durs.end());
    }
    if (t & 1)
        for (int& p : b.pitches) p = 2 * a.pitches.front() - p;
    return b;
}

int sign(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

// The window's key under transformation t: its intervals (or their signs) then its rhythm against its first duration.
std::vector<int> keyOf(const Shape& sh, int t, bool contour)
{
    const Shape b = transformed(sh, t);
    std::vector<int> k;
    for (int i : intervalsOfShape(b)) k.push_back(contour ? sign(i) : i);
    k.push_back(1 << 20);  // separator
    for (double d : b.durs) k.push_back(int(std::lround(d / b.durs.front() * 96)));
    return k;
}

std::vector<int> canonical(const Shape& sh, bool contour)
{
    std::vector<int> best = keyOf(sh, 0, contour);
    for (int t = 1; t < 4; ++t) best = std::min(best, keyOf(sh, t, contour));
    return best;
}

bool allowedScale(double k)
{
    static const double ok[] = {0.25, 1.0 / 3, 0.5, 2.0 / 3, 1, 1.5, 2, 3, 4};
    for (double v : ok)
        if (std::abs(k - v) < 1e-3) return true;
    return false;
}

// How window b relates to the theme a: the first transformation (as written, inversion, retrograde, retrograde
// inversion) whose intervals match exactly; else the first whose contour matches (a free variant). The durations must
// be the theme's scaled by 1/4 .. 4. False when nothing matches.
bool relate(const Shape& a, const Shape& b, MotifOccurrence& o)
{
    const std::vector<int> Ib = intervalsOfShape(b);
    for (int pass = 0; pass < 2; ++pass) {
        for (int t = 0; t < 4; ++t) {
            const Shape ta = transformed(a, t);
            const double k = b.durs.front() / ta.durs.front();
            if (!allowedScale(k)) continue;
            bool rhythm = true;
            for (size_t i = 0; i < b.durs.size() && rhythm; ++i) rhythm = std::abs(b.durs[i] - k * ta.durs[i]) < 1e-4;
            if (!rhythm) continue;
            const std::vector<int> Ia = intervalsOfShape(ta);
            bool match = true;
            for (size_t i = 0; i < Ia.size() && match; ++i) match = pass == 0 ? Ia[i] == Ib[i] : sign(Ia[i]) == sign(Ib[i]);
            if (!match) continue;
            o.exact = pass == 0;
            o.inversion = t & 1;
            o.retrograde = t & 2;
            o.scale = std::abs(k - 1) < 1e-3 ? 1 : k;
            o.transpose = b.pitches.front() - ta.pitches.front();
            return true;
        }
    }
    return false;
}

std::string shapeWords(const std::vector<int>& I)
{
    if (I.empty()) return "single note";
    int steps = 0, skips = 0, same = 0, net = 0;
    for (int i : I) {
        const int a = std::abs(i);
        net += i;
        same += a == 0;
        steps += a >= 1 && a <= 2;
        skips += a >= 3 && a <= 5;
    }
    const int n = int(I.size());
    std::string kind = same == n ? "repeated notes"
                       : steps == n ? "scale"
                       : 3 * skips >= 2 * n ? "broken chord (arpeggio)"
                       : 2 * steps >= n ? "mostly steps"
                                        : "leaps";
    if (same == n) return kind;
    return std::string(net > 0 ? "rising " : net < 0 ? "falling " : "turning ") + kind;
}

}  // namespace

std::string MotifOccurrence::relation() const
{
    if (theme) return "theme";
    std::string pitch = inversion && retrograde ? "retrograde inversion" : inversion ? "inversion" : retrograde ? "retrograde" : "";
    std::vector<std::string> parts;
    if (!exact) parts.push_back(pitch.empty() ? "variant" : "variant of the " + pitch);
    else if (!pitch.empty()) parts.push_back(pitch);
    if (scale > 1 + 1e-6) parts.push_back("augmentation x" + scaleText(scale));
    if (scale < 1 - 1e-6) parts.push_back("diminution x" + scaleText(scale));
    if (exact && transpose != 0) {
        const std::string t = (transpose > 0 ? "+" : "") + std::to_string(transpose);
        if (parts.empty()) parts.push_back("transposition " + t);
        else parts.back() += " at " + t;
    }
    if (parts.empty()) return "repeat";
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? ", " : "") + parts[i];
    return out;
}

std::vector<Motif> motifsOf(const Score& s, const MotifOptions& opt)
{
    std::vector<Line> lines = linesOf(s);
    size_t total = 0;
    for (Line& l : lines) {
        if (total + l.notes.size() > kMaxMotifNotes) {
            const size_t keep = kMaxMotifNotes > total ? kMaxMotifNotes - total : 0;
            l.notes.resize(keep), l.segment.resize(keep);
        }
        total += l.notes.size();
    }
    const int minN = std::max(2, opt.minNotes), maxN = std::max(minN, opt.maxNotes);
    std::vector<std::vector<char>> used(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) used[i].assign(lines[i].notes.size(), 0);
    std::vector<Motif> out;
    while (int(out.size()) < opt.most) {
        struct Best {
            int score = 0, len = 0;
            double start = 1e300;
            std::vector<std::pair<Window, MotifOccurrence>> members;
        } best;
        for (int L = maxN; L >= minN; --L) {
            std::vector<Window> wins;
            for (size_t li = 0; li < lines.size(); ++li) {
                const Line& l = lines[li];
                for (int f = 0; f + L <= int(l.notes.size()); ++f) {
                    if (l.segment[size_t(f)] != l.segment[size_t(f + L - 1)]) continue;
                    bool free = true;
                    for (int k = 0; k < L && free; ++k) free = !used[li][size_t(f + k)];
                    if (free) wins.push_back({int(li), f, L, s.events[size_t(l.notes[size_t(f)])].start});
                }
            }
            std::map<std::vector<int>, std::vector<size_t>> groups;
            std::vector<Shape> shapes(wins.size());
            for (size_t w = 0; w < wins.size(); ++w) {
                shapes[w] = shapeOf(s, lines, wins[w]);
                groups[canonical(shapes[w], true)].push_back(w);
            }
            for (auto& [key, members] : groups) {
                if (members.size() < 2) continue;
                // The theme: the earliest window of a strict pattern (exact intervals) found at least twice.
                std::map<std::vector<int>, std::vector<size_t>> strict;
                for (size_t w : members) strict[canonical(shapes[w], false)].push_back(w);
                size_t theme = SIZE_MAX;
                for (auto& [sk, sm] : strict) {
                    if (sm.size() < 2) continue;
                    for (size_t w : sm)
                        if (theme == SIZE_MAX || wins[w].start < wins[theme].start - kEps ||
                            (std::abs(wins[w].start - wins[theme].start) <= kEps && wins[w].line < wins[theme].line))
                            theme = w;
                }
                if (theme == SIZE_MAX) continue;
                // Statements in time order; overlapping ones in a line give way to the earlier.
                std::vector<size_t> order = members;
                std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                    if (std::abs(wins[a].start - wins[b].start) > kEps) return wins[a].start < wins[b].start;
                    return wins[a].line < wins[b].line;
                });
                std::vector<std::pair<Window, MotifOccurrence>> kept;
                std::map<int, int> lineEnd;  // line -> first free note
                int exact = 0;
                for (size_t w : order) {
                    const Window& win = wins[w];
                    auto le = lineEnd.find(win.line);
                    if (le != lineEnd.end() && win.first < le->second) continue;
                    MotifOccurrence o;
                    if (w == theme) o.theme = true;
                    else if (!relate(shapes[theme], shapes[w], o)) continue;
                    lineEnd[win.line] = win.first + win.len;
                    exact += o.exact ? 1 : 0;
                    kept.push_back({win, o});
                }
                if (exact < 2) continue;
                const int score = int(kept.size()) * L;
                if (score > best.score || (score == best.score && L > best.len) ||
                    (score == best.score && L == best.len && wins[theme].start < best.start - kEps)) {
                    best.score = score, best.len = L, best.start = wins[theme].start;
                    best.members = kept;
                }
            }
        }
        if (best.score == 0) break;
        Motif m;
        m.id = int(out.size()) + 1;
        m.length = best.len;
        for (auto& [win, o] : best.members) {
            const Line& l = lines[size_t(win.line)];
            o.part = l.part, o.voice = l.voice;
            for (int k = 0; k < win.len; ++k) {
                o.events.push_back(l.notes[size_t(win.first + k)]);
                used[size_t(win.line)][size_t(win.first + k)] = 1;
            }
            const Event& e0 = s.events[size_t(o.events.front())];
            const Event& e1 = s.events[size_t(o.events.back())];
            o.start = e0.start, o.end = endOf(e1), o.bar = e0.bar, o.beat = e0.beat;
            if (o.theme) {
                const Shape sh = shapeOf(s, lines, win);
                m.intervals = intervalsOfShape(sh);
                m.durations = sh.durs;
            }
            m.occurrences.push_back(o);
        }
        for (int i : m.intervals) m.contour += i > 0 ? '+' : i < 0 ? '-' : '0';
        m.shape = shapeWords(m.intervals);
        // The period: the usual time between statements, when at least half the gaps are that long.
        std::vector<double> starts;
        for (const auto& o : m.occurrences) starts.push_back(o.start);
        std::sort(starts.begin(), starts.end());
        std::vector<double> gaps;
        for (size_t i = 1; i < starts.size(); ++i)
            if (starts[i] - starts[i - 1] > kEps) gaps.push_back(starts[i] - starts[i - 1]);
        if (!gaps.empty()) {
            std::vector<double> g = gaps;
            std::sort(g.begin(), g.end());
            const double med = g[g.size() / 2];
            int same = 0;
            for (double x : gaps) same += std::abs(x - med) < 1e-4;
            if (2 * same >= int(gaps.size())) m.period = med;
        }
        out.push_back(std::move(m));
    }
    return out;
}

std::string motifText(const Score& s, const Motif& m)
{
    std::string t = "M" + std::to_string(m.id) + ": " + std::to_string(m.length) + " notes, " + m.shape + ", contour " + m.contour;
    bool even = !m.durations.empty();
    for (double d : m.durations) even = even && std::abs(d - m.durations.front()) < 1e-6;
    if (even) t += ", " + std::to_string(m.durations.size()) + " " + noteValue(m.durations.front()) + "s";
    else {
        t += ", rhythm";
        for (double d : m.durations) t += " " + num(d);
    }
    t += "; " + std::to_string(m.occurrences.size()) + " statements";
    std::set<std::pair<int, int>> where;
    for (const auto& o : m.occurrences) where.insert({o.part, o.voice});
    if (where.size() == 1) t += " in part " + std::to_string(where.begin()->first) + " voice " + std::to_string(where.begin()->second);
    else t += " in " + std::to_string(where.size()) + " voices";
    if (m.period > 0) {
        t += ", every " + num(m.period) + " beats";
        if (!s.bars.empty()) {
            const double barLen = s.bars.front().length;
            const double perBar = barLen / m.period;
            if (std::abs(perBar - std::round(perBar)) < 1e-3 && perBar >= 1) t += " (" + num(perBar) + " a bar)";
        }
    }
    // Statements counted by kind, in a fixed order.
    std::map<std::string, int> kinds;
    for (const auto& o : m.occurrences) {
        const std::string k = o.theme ? "theme" : !o.exact ? "variant" : o.inversion && o.retrograde ? "retrograde inversion" : o.inversion ? "inversion"
                              : o.retrograde ? "retrograde" : o.scale > 1 + 1e-6 ? "augmentation" : o.scale < 1 - 1e-6 ? "diminution"
                              : o.transpose != 0 ? "transposition" : "repeat";
        kinds[k]++;
    }
    t += ":";
    bool firstKind = true;
    for (const char* k : {"theme", "repeat", "transposition", "inversion", "retrograde", "retrograde inversion", "augmentation", "diminution", "variant"}) {
        auto it = kinds.find(k);
        if (it == kinds.end()) continue;
        t += std::string(firstKind ? " " : ", ") + std::to_string(it->second) + " " + k + (it->second > 1 ? "s" : "");
        firstKind = false;
    }
    if (!m.occurrences.empty()) t += "; theme at bar " + std::to_string(m.occurrences.front().bar);
    return t;
}

// ==== intervals =======================================================================================================

namespace {
int intervalClass(int semitones)
{
    const int n = std::abs(semitones);
    if (n == 0) return 0;
    return n % 12 == 0 ? 12 : n % 12;
}
}  // namespace

const char* intervalName(int semitones)
{
    static const char* const n[] = {"P1", "m2", "M2", "m3", "M3", "P4", "TT", "P5", "m6", "M6", "m7", "M7", "P8"};
    return n[intervalClass(semitones)];
}
const char* intervalRatio(int semitones)
{
    static const char* const r[] = {"1:1", "16:15", "9:8", "6:5", "5:4", "4:3", "45:32", "3:2", "8:5", "5:3", "16:9", "15:8", "2:1"};
    return r[intervalClass(semitones)];
}
double intervalRatioValue(int semitones)
{
    static const double v[] = {1, 16.0 / 15, 9.0 / 8, 6.0 / 5, 5.0 / 4, 4.0 / 3, 45.0 / 32, 3.0 / 2, 8.0 / 5, 5.0 / 3, 16.0 / 9, 15.0 / 8, 2};
    return v[intervalClass(semitones)];
}

IntervalStats intervalsOf(const Score& s)
{
    IntervalStats st;
    st.melodic.resize(13), st.harmonic.resize(13);
    for (int i = 0; i <= 12; ++i) st.melodic[size_t(i)].semitones = st.harmonic[size_t(i)].semitones = i;
    for (const Line& l : linesOf(s))
        for (size_t k = 1; k < l.notes.size(); ++k) {
            st.melodic[size_t(intervalClass(s.events[size_t(l.notes[k])].pitch - s.events[size_t(l.notes[k - 1])].pitch))].count++;
            ++st.melodicTotal;
        }
    for (size_t i = 0; i < s.events.size();) {
        size_t j = i;
        while (j < s.events.size() && std::abs(s.events[j].start - s.events[i].start) <= kEps) ++j;
        for (size_t a = i; a < j; ++a)
            for (size_t b = a + 1; b < j; ++b) {
                if (s.events[a].rest() || s.events[b].rest()) continue;
                st.harmonic[size_t(intervalClass(s.events[a].pitch - s.events[b].pitch))].count++;
                ++st.harmonicTotal;
            }
        i = j;
    }
    for (auto& c : st.melodic) c.share = st.melodicTotal ? double(c.count) / st.melodicTotal : 0;
    for (auto& c : st.harmonic) c.share = st.harmonicTotal ? double(c.count) / st.harmonicTotal : 0;
    return st;
}

// ==== density =========================================================================================================

std::vector<DensityWindow> densityOf(const Score& s, double step)
{
    std::vector<DensityWindow> w;
    if (step <= kEps) {
        for (size_t i = 0; i < s.bars.size(); ++i) {
            DensityWindow d;
            d.start = s.bars[i].start, d.end = s.bars[i].start + s.bars[i].length, d.bar = int(i) + 1;
            w.push_back(d);
        }
    } else {
        const double end = pieceEnd(s), begin = s.bars.empty() ? 0 : s.bars.front().start;
        const long long n = std::min<long long>(200000, (long long)std::ceil((end - begin) / step - kEps));
        for (long long k = 0; k < n; ++k) {
            DensityWindow d;
            d.start = begin + double(k) * step, d.end = d.start + step, d.bar = barIndex(s, d.start) + 1;
            w.push_back(d);
        }
    }
    if (w.empty()) return w;
    std::vector<double> velSum(w.size(), 0);
    for (const Event& e : s.events) {
        if (e.rest()) continue;
        auto it = std::upper_bound(w.begin(), w.end(), e.start + kEps, [](double x, const DensityWindow& d) { return x < d.end; });
        if (it != w.end() && it->start <= e.start + kEps) {
            it->notes++;
            velSum[size_t(it - w.begin())] += e.velocity;
        }
        for (; it != w.end() && it->start < endOf(e) - kEps; ++it) {
            it->low = it->low < 0 ? e.pitch : std::min(it->low, e.pitch);
            it->high = std::max(it->high, e.pitch);
        }
    }
    for (size_t i = 0; i < w.size(); ++i) {
        const double len = w[i].end - w[i].start;
        w[i].density = len > kEps ? w[i].notes / len : 0;
        w[i].velocity = w[i].notes ? velSum[i] / w[i].notes : 0;
    }
    return w;
}

int densityPeak(const std::vector<DensityWindow>& w)
{
    int best = -1;
    for (size_t i = 0; i < w.size(); ++i)
        if (best < 0 || w[i].density > w[size_t(best)].density + 1e-9) best = int(i);
    return best;
}

// ==== form ============================================================================================================

namespace {

struct Token {
    long long pos, dur;
    int pitch;
    bool operator<(const Token& o) const { return std::tie(pos, dur, pitch) < std::tie(o.pos, o.dur, o.pitch); }
};

// How alike two bars are: every note, and the melody's line alone.
struct BarMatch {
    double v = 0;         // 2 x matching notes / all notes
    int move = 0;         // semitones the later bar was moved by to match
    bool melody = false;  // only the melody's line matches (the accompaniment changed)
};

struct BarMatcher {
    size_t n = 0;
    double similar = 0.75;
    std::vector<std::vector<Token>> bars, mel;
    std::vector<int> low, high, melLow;
    std::vector<BarMatch> memo;
    std::vector<char> done;

    BarMatcher(const Score& s, size_t count, double similarity) : n(count), similar(similarity)
    {
        bars.resize(n), mel.resize(n), low.assign(n, 128), high.assign(n, -1), melLow.assign(n, 128);
        // The melody's line, when the piece has more than one.
        int mPart = 0, mVoice = 0;
        {
            const std::vector<Line> lines = linesOf(s);
            const int m = lines.size() >= 2 ? melodyIndex(lines, s) : -1;
            if (m >= 0) mPart = lines[size_t(m)].part, mVoice = lines[size_t(m)].voice;
        }
        for (const Event& e : s.events) {
            if (e.rest() || e.bar < 1 || size_t(e.bar) > n) continue;
            const size_t b = size_t(e.bar) - 1;
            const Token t{std::llround(e.beat * 48), std::llround(e.duration * 48), e.pitch};
            bars[b].push_back(t);
            low[b] = std::min(low[b], e.pitch), high[b] = std::max(high[b], e.pitch);
            if (e.part == mPart && e.voice == mVoice) mel[b].push_back(t), melLow[b] = std::min(melLow[b], e.pitch);
        }
        for (auto& t : bars) std::sort(t.begin(), t.end());
        for (auto& t : mel) std::sort(t.begin(), t.end());
        memo.resize(n * n), done.assign(n * n, 0);
    }

    static double share(const std::vector<Token>& a, const std::vector<Token>& b, int t)
    {
        size_t x = 0, y = 0, m = 0;
        while (x < a.size() && y < b.size()) {
            const Token tb{b[y].pos, b[y].dur, b[y].pitch + t};
            if (a[x] < tb) ++x;
            else if (tb < a[x]) ++y;
            else ++m, ++x, ++y;
        }
        return 2.0 * double(m) / double(a.size() + b.size());
    }

    // Every note: 2 x matching notes / all notes, as written or moved so the lowest (or highest) notes meet; and that
    // move (j to i).
    BarMatch full(size_t i, size_t j) const
    {
        if (i > j) std::swap(i, j);
        BarMatch r;
        const auto &a = bars[i], &b = bars[j];
        if (a.empty() && b.empty()) r.v = 1;
        else if (!a.empty() && !b.empty() && 2 * std::min(a.size(), b.size()) >= std::max(a.size(), b.size())) {
            for (int t : {0, low[i] - low[j], high[i] - high[j]}) {
                const double v = share(a, b, t);
                if (v > r.v + 1e-9) r.v = v, r.move = t;
            }
        }
        return r;
    }

    // As full(), or the melody's line alone (as written, or moved by octaves) when every note together is not alike.
    BarMatch sim(size_t i, size_t j)
    {
        if (i > j) std::swap(i, j);
        const size_t at = i * n + j;
        if (done[at]) return memo[at];
        BarMatch r = full(i, j);
        const auto &a = mel[i], &b = mel[j];
        if (r.v < similar - 1e-9 && !a.empty() && !b.empty() && 2 * std::min(a.size(), b.size()) >= std::max(a.size(), b.size())) {
            double v = share(a, b, 0);
            int move = 0;
            if (const int t = melLow[i] - melLow[j]; t != 0 && t % 12 == 0)
                if (const double w = share(a, b, t); w > v + 1e-9) v = w, move = t;
            if (v >= similar - 1e-9) r.v = v, r.move = move, r.melody = true;
        }
        done[at] = 1;
        return memo[at] = r;
    }
};

std::string letter(int k, bool upper)
{
    std::string s(1, char((upper ? 'A' : 'a') + k % 26));
    if (k >= 26) s += std::to_string(k / 26);
    return s;
}

std::string baseOf(const std::string& label) { return label.empty() || label.back() != '\'' ? label : label.substr(0, label.size() - 1); }

}  // namespace

Form formOf(const Score& s, const std::vector<Phrase>& phrases, double similar, int minRun)
{
    Form f;
    const size_t n = std::min(s.bars.size(), kMaxFormBars);
    if (n == 0) {
        f.kind = "empty";
        return f;
    }
    if (s.bars.size() > n) f.notes.push_back("only the first " + std::to_string(n) + " bars compared");
    const size_t minBars = size_t(std::max(1, minRun));
    BarMatcher bm(s, n, similar);
    auto alike = [&](size_t i, size_t j) { return bm.sim(i, j).v >= similar - 1e-9; };
    // Bar material: the most similar earlier bar's letter when at least `similar` (with ' when changed or moved), else new.
    int letters = 0;
    std::vector<int> barSource(n, -1);
    for (size_t j = 0; j < n; ++j) {
        double best = 0;
        int bi = -1;
        bool changed = false;
        for (size_t i = 0; i < j; ++i) {
            const BarMatch m = bm.sim(i, j);
            if (m.v > best + 1e-9) best = m.v, bi = int(i), changed = m.move != 0 || m.melody;
        }
        if (bi >= 0 && best >= similar - 1e-9) {
            f.barLabels.push_back(baseOf(f.barLabels[size_t(bi)]) + (best < 0.95 || changed ? "'" : ""));
            barSource[j] = bi;
        } else {
            f.barLabels.push_back(letter(letters++, false));
        }
    }
    // How long a return has to be for chance not to explain it: p the share of pairs of sounding bars that are alike by
    // themselves (the bars before them and the bars after them are not: a pair inside a longer repeat is that repeat, not
    // chance), N the pairs; the fewest bars L (Min Bars at least) with N x p^L under 1.
    {
        std::vector<size_t> sounding;
        for (size_t i = 0; i < n; ++i)
            if (!bm.bars[i].empty()) sounding.push_back(i);
        const double pairs = double(sounding.size()) * double(sounding.size() - (sounding.empty() ? 0 : 1)) / 2;
        double same = 0;
        for (size_t a = 0; a < sounding.size(); ++a)
            for (size_t b = a + 1; b < sounding.size(); ++b) {
                const size_t i = sounding[a], j = sounding[b];
                if (!alike(i, j)) continue;
                if (i > 0 && alike(i - 1, j - 1)) continue;
                if (j + 1 < n && alike(i + 1, j + 1)) continue;
                same += 1;
            }
        f.alike = pairs > 0 ? same / pairs : 0;
        size_t need = minBars;
        while (need < n && pairs * std::pow(f.alike, double(need)) >= 1.0) ++need;
        f.returnBars = int(need);
        if (need > minBars)
            f.notes.push_back("single bars are often alike here (" + pct(f.alike) + " of the pairs of bars): a return is " + std::to_string(need) +
                              " bars or more, shorter repeats are the texture");
    }
    // run[i * n + j]: how many bars from i and from j on are alike, pair by pair.
    std::vector<unsigned short> run(n * n, 0);
    for (size_t i = n; i-- > 0;)
        for (size_t j = n; j-- > i + 1;)
            if (alike(i, j)) run[i * n + j] = (unsigned short)(1 + (j + 1 < n ? run[(i + 1) * n + j + 1] : 0));
    // Returns: reading from the start, the longest stretch of at least that many bars repeating earlier bars.
    struct Return {
        size_t from, to, len;
    };
    std::vector<Return> returns;
    for (size_t j = 1; j < n;) {
        size_t bestL = 0, bestI = 0;
        for (size_t i = 0; i < j; ++i) {
            const size_t L = std::min<size_t>(run[i * n + j], j - i);
            if (L > bestL) bestL = L, bestI = i;
        }
        if (bestL >= size_t(f.returnBars)) {
            returns.push_back({bestI, j, bestL});
            j += bestL;
        } else {
            ++j;
        }
    }
    // The bounds, each weighing the bars of the returns that end on it (a phrase's start 1); the piece's ends stay.
    std::map<size_t, double> weight;
    for (const Return& r : returns)
        for (size_t b : {r.from, r.from + r.len, r.to, r.to + r.len}) weight[b] += double(r.len);
    if (returns.empty())
        for (const Phrase& p : phrases)
            if (p.barFrom >= 1 && size_t(p.barFrom) <= n) weight[size_t(p.barFrom) - 1] += 1;
    // A return that repeats inside itself (four statements of one phrase would read A A AA): cut at its own period, the
    // shortest shift, of a return's least length or more, under which both stretches match themselves.
    for (const Return& r : returns)
        for (size_t d = size_t(f.returnBars); 2 * d <= r.len; ++d) {
            if (size_t(run[r.to * n + r.to + d]) + d < r.len || size_t(run[r.from * n + r.from + d]) + d < r.len) continue;
            for (size_t k = d; k < r.len; k += d) weight[r.to + k] += double(d), weight[r.from + k] += double(d);
            break;
        }
    // A return has the sections of what it brings back: a bound inside one stretch is carried to the same place in the
    // other (until nothing is added), so a repeat played out reads like the first time through.
    for (bool added = true; added;) {
        added = false;
        for (const Return& r : returns)
            for (size_t k = 1; k < r.len; ++k) {
                const bool a = weight.count(r.from + k) > 0, b = weight.count(r.to + k) > 0;
                if (a == b) continue;
                if (a) weight[r.to + k] = weight[r.from + k];
                else weight[r.from + k] = weight[r.to + k];
                added = true;
            }
    }
    weight[0] = weight[n] = 1e300;
    // No section shorter than Min Bars: of two bounds too close, the weaker goes (the lightest such pair first).
    for (;;) {
        std::vector<size_t> b;
        for (const auto& [at, w] : weight) b.push_back(at);
        size_t drop = n + 1;
        double least = 1e300;
        for (size_t k = 0; k + 1 < b.size(); ++k) {
            if (b[k + 1] - b[k] >= minBars) continue;
            const double w0 = weight[b[k]], w1 = weight[b[k + 1]];
            if (std::min(w0, w1) >= least) continue;
            least = std::min(w0, w1);
            drop = w0 <= w1 ? b[k] : b[k + 1];
        }
        if (drop > n) break;
        weight.erase(drop);
    }
    std::vector<size_t> b;
    for (const auto& [at, w] : weight) b.push_back(at);
    int sectionLetters = 0;
    for (size_t k = 0; k + 1 < b.size(); ++k) {
        Section sec;
        sec.barFrom = int(b[k]) + 1, sec.barTo = int(b[k + 1]);
        sec.start = s.bars[b[k]].start;
        sec.end = s.bars[b[k + 1] - 1].start + s.bars[b[k + 1] - 1].length;
        // The earliest section it brings back, bar by bar from their starts: that section's letter.
        const size_t len = b[k + 1] - b[k];
        for (size_t m = 0; m < f.sections.size(); ++m) {
            const Section& o = f.sections[m];
            const size_t olen = size_t(o.barTo - o.barFrom + 1), both = std::min(len, olen);
            if (2 * both < std::max(len, olen)) continue;
            double sum = 0, sumFull = 0;
            bool moved = false, melody = false;
            for (size_t q = 0; q < both; ++q) {
                const BarMatch x = bm.sim(size_t(o.barFrom) - 1 + q, b[k] + q);
                sum += x.v;
                sumFull += x.melody ? bm.full(size_t(o.barFrom) - 1 + q, b[k] + q).v : x.v;
                if (x.v >= similar - 1e-9) moved = moved || x.move != 0, melody = melody || x.melody;
            }
            const double mean = sum / double(both);
            if (mean < similar - 1e-9) continue;
            sec.label = baseOf(o.label) + (sumFull / double(both) < 0.95 || moved || len != olen ? "'" : "");
            sec.returnOf = int(m);
            sec.similarity = mean;
            sec.melodyOnly = melody && sumFull / double(both) < similar - 1e-9;
            break;
        }
        if (sec.label.empty()) sec.label = letter(sectionLetters++, true);
        f.sections.push_back(sec);
    }
    for (const Section& sec : f.sections)
        if (sec.melodyOnly)
            f.notes.push_back(sec.label + " (bars " + std::to_string(sec.barFrom) + "-" + std::to_string(sec.barTo) + ") brings back " +
                              f.sections[size_t(sec.returnOf)].label + "'s melody over a changed accompaniment");
    // How intense each section is, and its role in a sequence.
    {
        std::vector<map::Ev> ev;
        ev.reserve(s.events.size());
        for (const Event& e : s.events) {
            map::Ev v;
            v.start = e.start, v.duration = e.duration, v.pitch = e.pitch, v.velocity = e.velocity, v.part = e.part, v.voice = e.voice, v.bar = e.bar, v.beat = e.beat;
            ev.push_back(v);
        }
        std::vector<map::Section> secs;
        for (const Section& sec : f.sections) {
            map::Section m;
            m.label = sec.label, m.start = sec.start, m.length = sec.end - sec.start;
            secs.push_back(m);
        }
        const std::vector<map::SectionMeasure> ms = map::measureSections(ev, secs, &f.intensityBy);
        for (size_t i = 0; i < secs.size(); ++i) {
            Section& sec = f.sections[i];
            sec.intensity = secs[i].intensity = ms[i].intensity;
            sec.density = ms[i].density, sec.loudness = ms[i].loudness, sec.texture = ms[i].texture, sec.high = ms[i].high;
        }
        map::assignRoles(secs, &f.climax);
        for (size_t i = 0; i < secs.size(); ++i) f.sections[i].role = secs[i].role;
    }
    std::vector<std::string> S;
    for (const Section& sec : f.sections) {
        f.letters += (f.letters.empty() ? "" : " ") + sec.label;
        S.push_back(baseOf(sec.label));
    }
    // The kind, from the section letters (primes left out).
    std::string joined;
    for (const auto& x : S) joined += x;
    std::set<std::string> distinct(S.begin(), S.end());
    const size_t ns = S.size();
    auto rondo = [&] {
        if (ns < 5 || ns % 2 == 0) return false;
        int as = 0;
        for (size_t i = 0; i < ns; ++i) {
            if ((i % 2 == 0) != (S[i] == S[0])) return false;
            as += S[i] == S[0];
        }
        return as >= 3;
    };
    if (ns == 1) f.kind = "one section";
    else if (distinct.size() == 1) f.kind = "strophic (" + joined + ")";
    else if (ns == 3 && S[0] == S[2] && S[1] != S[0]) f.kind = "ternary (ABA)";
    else if (ns == 4 && S[0] == S[1] && S[1] == S[3] && S[2] != S[0]) f.kind = "song form (AABA)";
    else if (rondo()) f.kind = "rondo (" + joined + ")";
    else if (ns == 2) f.kind = "binary (AB)";
    else if (ns == 4 && S[0] == S[1] && S[2] == S[3]) f.kind = "binary with repeats (AABB)";
    else if (distinct.size() == ns) f.kind = "through-composed";
    else f.kind = "sections " + joined;
    // Single bars brought back outside the returns.
    std::vector<char> inReturn(n, 0);
    for (const Return& r : returns)
        for (size_t q = 0; q < r.len; ++q) inReturn[r.to + q] = 1;
    int said = 0;
    for (size_t j = 0; j < n && said < 6; ++j)
        if (barSource[j] >= 0 && !inReturn[j]) {
            f.notes.push_back("bar " + std::to_string(j + 1) + " brings back bar " + std::to_string(barSource[j] + 1));
            ++said;
        }

    // Fugue: the first line's opening until the second line enters is the subject.
    std::vector<Line> lines = linesOf(s);
    std::sort(lines.begin(), lines.end(), [&](const Line& a, const Line& b) {
        return s.events[size_t(a.notes.front())].start < s.events[size_t(b.notes.front())].start;
    });
    if (lines.size() >= 2) {
        const double second = s.events[size_t(lines[1].notes.front())].start;
        const Line& l0 = lines[0];
        std::vector<int> subj;
        for (size_t k = 0; k < l0.notes.size() && subj.size() < 12; ++k) {
            const Event& e = s.events[size_t(l0.notes[k])];
            if (e.start >= second - kEps || l0.segment[k] != l0.segment[0]) break;
            subj.push_back(l0.notes[k]);
        }
        if (subj.size() >= 4) {
            const size_t len = subj.size();
            std::vector<FugueEntry> entries;
            for (const Line& l : lines) {
                for (size_t f0 = 0; f0 + len <= l.notes.size();) {
                    bool rhythm = l.segment[f0] == l.segment[f0 + len - 1];
                    int changed = 0;
                    bool tonal = true;
                    for (size_t k = 0; k < len && rhythm; ++k) {
                        const Event& a = s.events[size_t(subj[k])];
                        const Event& e = s.events[size_t(l.notes[f0 + k])];
                        if (k + 1 < len) rhythm = std::abs(a.duration - e.duration) < 1e-4;  // the last note may be held
                        if (k > 0) {
                            const int ia = a.pitch - s.events[size_t(subj[k - 1])].pitch;
                            const int ie = e.pitch - s.events[size_t(l.notes[f0 + k - 1])].pitch;
                            if (ia != ie) ++changed, tonal = tonal && std::abs(ia - ie) <= 2;
                        }
                    }
                    if (rhythm && (changed == 0 || (changed == 1 && tonal))) {
                        const Event& e = s.events[size_t(l.notes[f0])];
                        FugueEntry fe;
                        fe.part = l.part, fe.voice = l.voice, fe.start = e.start, fe.bar = e.bar;
                        fe.transpose = e.pitch - s.events[size_t(subj[0])].pitch;
                        fe.tonal = changed == 1;
                        entries.push_back(fe);
                        f0 += len;
                    } else {
                        ++f0;
                    }
                }
            }
            std::sort(entries.begin(), entries.end(), [](const FugueEntry& a, const FugueEntry& b) { return a.start < b.start; });
            std::set<std::pair<int, int>> voices;
            for (const auto& e : entries) voices.insert({e.part, e.voice});
            // A fugal exposition: the second line opens with the subject (an answer), and three entries or more.
            bool answer = false;
            const Event& firstOfSecond = s.events[size_t(lines[1].notes.front())];
            for (const auto& e : entries)
                answer = answer || (e.part == lines[1].part && e.voice == lines[1].voice && std::abs(e.start - firstOfSecond.start) < kEps);
            if (answer && entries.size() >= 3 && voices.size() >= 2) {
                f.entries = entries;
                const std::string fe = "fugue (" + std::to_string(entries.size()) + " subject entries)";
                f.kind = f.kind == "one section" || f.kind == "through-composed" ? fe : f.kind + "; " + fe;
            }
        }
    }
    return f;
}

// ==== the structure summary ===========================================================================================

Structure analyse(const Score& s)
{
    Structure st;
    for (const TimeChange& t : s.times) st.meters.push_back(meterOf(t.numerator, t.denominator));
    if (st.meters.empty()) st.meters.push_back(s.bars.empty() ? meterOf(4, 4) : meterOf(s.bars[0].numerator, s.bars[0].denominator));
    st.chords = chordsOf(s);
    st.keys = keysOf(s);
    {
        const std::vector<bool> p = passingNotes(s);
        st.passing = int(std::count(p.begin(), p.end(), true));
        const std::vector<Line> lines = linesOf(s);
        const int m = melodyIndex(lines, s);
        if (m >= 0) {
            st.melodyPart = lines[size_t(m)].part, st.melodyVoice = lines[size_t(m)].voice;
            double top = -1e300;
            for (const Line& l : lines) top = std::max(top, l.meanPitch);
            st.melodyTop = lines[size_t(m)].meanPitch >= top - 1e-9;
        }
    }
    st.bars = barsOf(s, st.chords);
    st.phrases = phrasesOf(s, st.chords);
    st.motifs = motifsOf(s);
    st.intervals = intervalsOf(s);
    st.density = densityOf(s);
    st.form = formOf(s, st.phrases);
    int sounding = 0;
    for (const Chord& c : st.chords) sounding += c.pcs != 0;
    st.chordsPerBar = s.bars.empty() ? 0 : double(sounding) / double(s.bars.size());
    return st;
}

namespace {

std::string topIntervals(const std::vector<IntervalCount>& v, int total, size_t most)
{
    std::vector<IntervalCount> c = v;
    std::stable_sort(c.begin(), c.end(), [](const IntervalCount& a, const IntervalCount& b) { return a.count > b.count; });
    std::string t;
    for (size_t i = 0; i < c.size() && i < most && c[i].count > 0; ++i)
        t += std::string(i ? ", " : "") + intervalName(c[i].semitones) + " " + intervalRatio(c[i].semitones) + " " + std::to_string(c[i].count) + " (" + pct(c[i].share) + ")";
    return total ? t : std::string("none");
}

std::string harmonicRhythm(double perBar)
{
    if (perBar <= 0) return "no chords";
    if (std::abs(perBar - std::round(perBar)) < 0.05)
        return std::round(perBar) == 1 ? std::string("1 chord a bar") : num(std::round(perBar)) + " chords a bar";
    if (perBar < 1) return "1 chord every " + num(1 / perBar) + " bars";
    return num(perBar) + " chords a bar";
}

}  // namespace

std::string structureText(const Score& s, const Structure& st)
{
    std::string t = summary(s) + "\n";
    t += "Metre: ";
    for (size_t i = 0; i < st.meters.size(); ++i) t += (i ? " | " : "") + meterText(st.meters[i]);
    t += "\n";
    if (!st.bars.empty()) {
        int total = 0, busy = 0, sparse = 0;
        for (size_t i = 0; i < st.bars.size(); ++i) {
            total += st.bars[i].notes;
            if (st.bars[i].notes > st.bars[size_t(busy)].notes) busy = int(i);
            if (st.bars[i].notes < st.bars[size_t(sparse)].notes) sparse = int(i);
        }
        double beats = 0;
        for (const auto& b : st.bars) beats += b.length;
        t += "Bars: " + num(double(total) / double(st.bars.size())) + " notes a bar on average (" + num(beats > 0 ? total / beats : 0) +
             " a beat); busiest bar " + std::to_string(busy + 1) + " (" + std::to_string(st.bars[size_t(busy)].notes) + "), sparsest bar " +
             std::to_string(sparse + 1) + " (" + std::to_string(st.bars[size_t(sparse)].notes) + ")\n";
    }
    t += "Harmony: ";
    int shown = 0;
    for (const Chord& c : st.chords) {
        if (!c.pcs) continue;
        if (shown == 16) {
            t += " | ...";
            break;
        }
        t += (shown ? " | " : "") + c.name;
        ++shown;
    }
    t += " - " + harmonicRhythm(st.chordsPerBar);
    if (st.passing) t += "; " + std::to_string(st.passing) + " passing or neighbour notes left out of the chords";
    t += "\n";
    // Card 77J: the keys (written, or read from the notes) and the melody's line.
    t += std::string("Keys") + (s.keys.size() >= 2 ? "" : s.keys.empty() ? " (read from the notes)" : " (from the notes; written " + keyName(s.keys[0].fifths, s.keys[0].minor) + ")") + ": ";
    for (size_t i = 0; i < st.keys.size() && i < 12; ++i)
        t += (i ? ", then " : "") + keyName(st.keys[i].fifths, st.keys[i].minor) + " from bar " + std::to_string(st.keys[i].bar);
    if (st.keys.empty()) t += "none";
    t += "\n";
    if (st.melodyPart > 0)
        t += "Melody: part " + std::to_string(st.melodyPart) + " voice " + std::to_string(st.melodyVoice) +
             (st.melodyTop ? " (the top line)" : " (not the top line: the line above it accompanies)") + "\n";
    t += "Phrases: " + std::to_string(st.phrases.size());
    for (size_t i = 0; i < st.phrases.size() && i < 12; ++i)
        t += std::string(i ? "; " : ": ") + "bars " + std::to_string(st.phrases[i].barFrom) + "-" + std::to_string(st.phrases[i].barTo) + " (" + st.phrases[i].ending + ")";
    if (st.phrases.size() > 12) t += "; ...";
    t += "\n";
    t += "Motifs: " + std::to_string(st.motifs.size());
    bool variants = false;  // card 64D: say what a "variant" is, once
    for (const Motif& m : st.motifs)
        for (const auto& o : m.occurrences) variants = variants || !o.exact;
    t += variants ? " (a variant keeps the theme's contour and rhythm, not its exact intervals)\n" : "\n";
    for (size_t i = 0; i < st.motifs.size() && i < 4; ++i) t += "  " + motifText(s, st.motifs[i]) + "\n";
    t += "Intervals: melodic " + topIntervals(st.intervals.melodic, st.intervals.melodicTotal, 5) + "; harmonic " +
         topIntervals(st.intervals.harmonic, st.intervals.harmonicTotal, 4) + "\n";
    const int peak = densityPeak(st.density);
    if (peak >= 0) {
        int low = 0, wide = 0;
        for (size_t i = 0; i < st.density.size(); ++i) {
            if (st.density[i].density < st.density[size_t(low)].density - 1e-9) low = int(i);
            if (st.density[i].range() > st.density[size_t(wide)].range()) wide = int(i);
        }
        const DensityWindow& w = st.density[size_t(wide)];
        // Card 64D: an even texture has no peak worth placing a climax on; say so rather than name the first bar.
        if (st.density[size_t(peak)].density - st.density[size_t(low)].density < 1e-9)
            t += "Density: even, " + num(st.density[size_t(peak)].density) + " notes a beat in every bar (no peak); widest range bar " + std::to_string(w.bar) +
                 " (" + pitchName(w.low) + "-" + pitchName(w.high) + ")\n";
        else
            t += "Density: peak bar " + std::to_string(st.density[size_t(peak)].bar) + " (" + num(st.density[size_t(peak)].density) + " notes a beat), lowest bar " +
                 std::to_string(st.density[size_t(low)].bar) + " (" + num(st.density[size_t(low)].density) + "); widest range bar " + std::to_string(w.bar) + " (" +
                 pitchName(w.low) + "-" + pitchName(w.high) + ")\n";
    }
    t += "Form: bars";
    for (size_t i = 0; i < st.form.barLabels.size() && i < 64; ++i) t += " " + st.form.barLabels[i];
    if (st.form.barLabels.size() > 64) t += " ...";
    t += "; sections";
    // Card 64D: bars and beats (the mapping nodes work in beats: a quarter note = 1).
    // 2026-12-23: a piece with many sections (a long score, repeats played out) lists the first kSummarySections here
    // and says how many more there are: read_music op=form gives every one.
    const size_t listed = std::min(st.form.sections.size(), kSummarySections);
    const std::string moreSections = st.form.sections.size() > listed ? " ... and " + std::to_string(st.form.sections.size() - listed) + " more" : std::string();
    for (size_t i = 0; i < listed; ++i) {
        const Section& sec = st.form.sections[i];
        t += " " + sec.label + " (bars " + std::to_string(sec.barFrom) + "-" + std::to_string(sec.barTo) + ", beats " + num(sec.start) + "-" + num(sec.end) + ")";
    }
    if (!moreSections.empty()) t += moreSections + " (" + std::to_string(st.form.sections.size()) + " sections: read_music op=form lists every one)";
    t += "; " + (st.form.kind.size() > 120 ? st.form.kind.substr(0, 120) + " ..." : st.form.kind);
    for (const std::string& n : st.form.notes) t += "; " + n;
    if (!st.form.entries.empty()) {
        t += "; entries:";
        for (const auto& e : st.form.entries)
            t += " part " + std::to_string(e.part) + " voice " + std::to_string(e.voice) + " bar " + std::to_string(e.bar) + " (" +
                 (e.transpose >= 0 ? "+" : "") + std::to_string(e.transpose) + (e.tonal ? ", tonal" : "") + ")";
    }
    t += "\n";
    // Card 64D: the relations an AI plans space from (get_guide topic=music_space), and the nodes that take them as they are.
    // 2026-12-23: how intense each section is (what Form to Sequence sizes them by), then the roles and how the climax
    // was decided.
    t += "Intensity:";
    for (size_t i = 0; i < listed; ++i) {
        const Section& sec = st.form.sections[i];
        t += std::string(i ? "," : "") + " " + sec.label + " " + num(std::round(sec.intensity * 100) / 100);
    }
    t += moreSections + " (0 to 1";
    if (st.form.intensityBy.empty()) t += "; density, loudness, register and texture are all even";
    else {
        t += "; from";
        for (size_t i = 0; i < st.form.intensityBy.size(); ++i) t += std::string(i ? ", " : " ") + st.form.intensityBy[i];
        t += ", the measures that differ between the sections";
    }
    t += ")\n";
    t += "Roles:";
    for (size_t i = 0; i < listed; ++i) t += std::string(i ? "," : "") + " " + st.form.sections[i].label + " " + st.form.sections[i].role;
    t += moreSections + " (" + st.form.climax + ")\n";
    if (moreSections.empty()) t += "Space: sections \"" + sectionsText(st.form) + "\" (label start length, beats) into music.map_form, or music.form's Sections as they are";
    else t += "Space: music.form's Sections as they are into music.map_form (" + std::to_string(st.form.sections.size()) + " sections; as text: read_music op=form's sections_text)";
    if (!st.motifs.empty()) t += "; music.motifs' Marks into music.map_motif (Motif=1 for M1)";
    // Card 64E: the per-bar mappings named too (a scoring agent counted notes by hand for a density facade).
    t += "; bars into music.map_bays; the events into music.map_density (density to spacing), music.map_solid_void (rests or notes to "
         "openings), music.map_pitch (pitch to height); get_guide topic=music_space\n";
    // 2026-12-23
    t += "Start: this answer's \"start\" is a nodes call that runs as it is (Read Music -> Form -> Form to Sequence, the masses baked): one mass a "
         "section, sized by intensity\n";
    return t;
}

std::vector<std::string> sectionRoles(const Score& s, const Form& f)
{
    (void)s;  // the roles are worked out with the form (formOf), from the sections' intensities
    std::vector<std::string> out;
    for (const Section& sec : f.sections) out.push_back(sec.role);
    return out;
}

std::string sectionsText(const Form& f)
{
    std::string t;
    for (const Section& sec : f.sections) t += (t.empty() ? "" : "; ") + sec.label + " " + num(sec.start) + " " + num(sec.end - sec.start);
    return t;
}

namespace {

using json::Value;

Value occurrenceJson(const Score& s, const MotifOccurrence& o)
{
    Value v = Value::object();
    v.set("part", Value::number(o.part));
    v.set("voice", Value::number(o.voice));
    v.set("bar", Value::number(o.bar));
    v.set("beat", Value::number(o.beat));
    v.set("start", Value::number(o.start));
    v.set("end", Value::number(o.end));
    v.set("relation", Value::string(o.relation()));
    v.set("exact", Value::boolean(o.exact));
    v.set("transpose", Value::number(o.transpose));
    v.set("scale", Value::number(o.scale));
    Value p = Value::array();
    for (int i : o.events) p.push(Value::number(s.events[size_t(i)].pitch));
    v.set("pitches", p);
    return v;
}

Value motifJson(const Score& s, const Motif& m, bool every)
{
    Value v = Value::object();
    v.set("id", Value::string("M" + std::to_string(m.id)));
    v.set("notes", Value::number(m.length));
    Value iv = Value::array(), du = Value::array();
    for (int i : m.intervals) iv.push(Value::number(i));
    for (double d : m.durations) du.push(Value::number(d));
    v.set("intervals", iv);
    v.set("durations", du);
    v.set("contour", Value::string(m.contour));
    v.set("shape", Value::string(m.shape));
    v.set("period_beats", Value::number(m.period));
    v.set("statements", Value::number(double(m.occurrences.size())));
    v.set("text", Value::string(motifText(s, m)));
    if (every) {
        Value occ = Value::array();
        for (size_t i = 0; i < m.occurrences.size() && i < 500; ++i) occ.push(occurrenceJson(s, m.occurrences[i]));
        v.set("occurrences", occ);
    } else {
        Value kinds = Value::object();
        std::map<std::string, int> count;
        for (const auto& o : m.occurrences) count[o.relation()]++;
        for (const auto& [k, n] : count) kinds.set(k, Value::number(n));
        v.set("relations", kinds);
    }
    return v;
}

Value formJson(const Score& sc, const Form& f, const std::vector<Phrase>& phrases, bool summary = false)
{
    Value v = Value::object();
    v.set("kind", Value::string(f.kind));
    v.set("letters", Value::string(f.letters));
    Value labels = Value::array();
    for (const auto& l : f.barLabels) labels.push(Value::string(l));
    v.set("bar_labels", labels);
    Value secs = Value::array();
    const std::vector<std::string> roles = sectionRoles(sc, f);  // card 64D
    // 2026-12-23: in the summary a piece with many sections gives the first kSummarySections (op=form gives every one).
    const size_t count = summary ? std::min(f.sections.size(), kSummarySections) : f.sections.size();
    for (size_t i = 0; i < count; ++i) {
        const Section& s = f.sections[i];
        Value o = Value::object();
        o.set("label", Value::string(s.label));
        o.set("bars", Value::array({Value::number(s.barFrom), Value::number(s.barTo)}));
        o.set("start", Value::number(s.start));
        o.set("end", Value::number(s.end));
        o.set("length", Value::number(s.end - s.start));
        if (i < roles.size()) o.set("role", Value::string(roles[i]));
        // 2026-12-23: how intense (0..1) and the measures behind it, so nothing is counted by hand.
        o.set("intensity", Value::number(std::round(s.intensity * 1000) / 1000));
        o.set("density", Value::number(std::round(s.density * 1000) / 1000));
        o.set("loudness", Value::number(std::round(s.loudness * 10) / 10));
        if (s.high >= 0) o.set("high", Value::string(pitchName(s.high)));
        o.set("texture", Value::number(std::round(s.texture * 100) / 100));
        if (s.returnOf >= 0) {
            o.set("returns", Value::string(f.sections[size_t(s.returnOf)].label));
            o.set("similarity", Value::number(std::round(s.similarity * 1000) / 1000));
            if (s.melodyOnly) o.set("changed", Value::string("accompaniment"));
        }
        secs.push(o);
    }
    v.set("sections", secs);
    if (count < f.sections.size()) {
        v.set("sections_count", Value::number(double(f.sections.size())));
        v.set("sections_note", Value::string("the first " + std::to_string(count) + " of " + std::to_string(f.sections.size()) +
                                             " sections: read_music op=form gives every one, and the music.form node's Sections carry them all"));
    } else {
        v.set("sections_text", Value::string(sectionsText(f)));  // card 64D: music.map_form's Sections as text
    }
    {  // 2026-12-23
        Value by = Value::array();
        for (const auto& x : f.intensityBy) by.push(Value::string(x));
        v.set("intensity_from", by);
        v.set("climax", Value::string(f.climax));
        v.set("return_bars", Value::number(f.returnBars));
        v.set("bars_alike", Value::number(std::round(f.alike * 1000) / 1000));
    }
    Value ph = Value::array();
    for (const Phrase& p : phrases) {
        Value o = Value::object();
        o.set("bars", Value::array({Value::number(p.barFrom), Value::number(p.barTo)}));
        o.set("start", Value::number(p.start));
        o.set("end", Value::number(p.end));
        o.set("ending", Value::string(p.ending));
        ph.push(o);
    }
    v.set("phrases", ph);
    if (!f.entries.empty()) {
        Value en = Value::array();
        for (const auto& e : f.entries) {
            Value o = Value::object();
            o.set("part", Value::number(e.part));
            o.set("voice", Value::number(e.voice));
            o.set("bar", Value::number(e.bar));
            o.set("start", Value::number(e.start));
            o.set("transpose", Value::number(e.transpose));
            o.set("tonal", Value::boolean(e.tonal));
            en.push(o);
        }
        v.set("fugue_entries", en);
    }
    Value notes = Value::array();
    for (const auto& n : f.notes) notes.push(Value::string(n));
    v.set("notes", notes);
    return v;
}

Value intervalsJson(const std::vector<IntervalCount>& v)
{
    Value a = Value::array();
    for (const auto& c : v) {
        if (!c.count) continue;
        Value o = Value::object();
        o.set("interval", Value::string(intervalName(c.semitones)));
        o.set("semitones", Value::number(c.semitones));
        o.set("ratio", Value::string(intervalRatio(c.semitones)));
        o.set("count", Value::number(c.count));
        o.set("share", Value::number(std::round(c.share * 1000) / 1000));
        a.push(o);
    }
    return a;
}

}  // namespace

std::string structureJson(const Score& s, const Structure& st, const std::string& what)
{
    Value o = Value::object();
    o.set("name", Value::string(s.name));
    if (what == "motifs") {
        Value m = Value::array();
        for (const Motif& x : st.motifs) m.push(motifJson(s, x, true));
        o.set("motifs", m);
        return json::write(o);
    }
    if (what == "form") {
        o.set("form", formJson(s, st.form, st.phrases));
        return json::write(o);
    }
    o.set("score", Value::string(summary(s)));
    Value meters = Value::array();
    for (const Meter& m : st.meters) meters.push(Value::string(meterText(m)));
    o.set("metre", meters);
    int fifths = 0;
    bool minor = false;
    keyAt(s, 0, fifths, minor);
    o.set("key", Value::string(s.keys.empty() ? std::string("not given") : keyName(fifths, minor)));
    {  // card 77J
        Value ks = Value::array();
        for (const KeyChange& k : st.keys) {
            Value x = Value::object();
            x.set("bar", Value::number(k.bar));
            x.set("key", Value::string(keyName(k.fifths, k.minor)));
            ks.push(x);
        }
        o.set("keys", ks);
        o.set("keys_from", Value::string(s.keys.size() >= 2 ? "written" : "notes"));
        o.set("passing_notes", Value::number(st.passing));
        if (st.melodyPart > 0) {
            Value m = Value::object();
            m.set("part", Value::number(st.melodyPart));
            m.set("voice", Value::number(st.melodyVoice));
            m.set("top_line", Value::boolean(st.melodyTop));
            o.set("melody", m);
        }
    }
    Value bars = Value::array();
    for (const BarInfo& b : st.bars) {
        Value x = Value::object();
        x.set("bar", Value::number(b.bar));
        x.set("notes", Value::number(b.notes));
        x.set("density", Value::number(std::round(b.density * 1000) / 1000));
        Value ch = Value::array();
        for (const auto& c : b.chords) ch.push(Value::string(c));
        x.set("chords", ch);
        bars.push(x);
        if (bars.items.size() >= 400) break;
    }
    o.set("bars", bars);
    o.set("harmonic_rhythm", Value::string(harmonicRhythm(st.chordsPerBar)));
    o.set("chords_per_bar", Value::number(std::round(st.chordsPerBar * 1000) / 1000));
    Value motifs = Value::array();
    for (const Motif& m : st.motifs) motifs.push(motifJson(s, m, false));
    o.set("motifs", motifs);
    Value iv = Value::object();
    iv.set("melodic", intervalsJson(st.intervals.melodic));
    iv.set("harmonic", intervalsJson(st.intervals.harmonic));
    o.set("intervals", iv);
    const int peak = densityPeak(st.density);
    if (peak >= 0) {
        Value d = Value::object();
        d.set("peak_bar", Value::number(st.density[size_t(peak)].bar));
        d.set("peak_density", Value::number(st.density[size_t(peak)].density));
        Value curve = Value::array();
        double lo = st.density[size_t(peak)].density;
        for (size_t i = 0; i < st.density.size() && i < 400; ++i) curve.push(Value::number(std::round(st.density[i].density * 1000) / 1000));
        for (const DensityWindow& w : st.density) lo = std::min(lo, w.density);
        d.set("per_bar", curve);
        d.set("even", Value::boolean(st.density[size_t(peak)].density - lo < 1e-9));  // card 64D: no peak to place a climax on
        o.set("density", d);
    }
    o.set("form", formJson(s, st.form, st.phrases, true));
    {
        // 2026-12-23: a call that runs as it is (an AI client took 7 calls to its first masses: the summary, a
        // describe_node, a build, a bake ...): Read Music -> Form -> Form to Sequence, the masses baked. The nodes carry
        // the score's name (rd_rondo), so a second score's call adds its own three beside the first's.
        std::string tag;
        for (const char ch : s.name) tag += std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' ? ch : '_';
        if (tag.empty()) tag = "score";
        const std::string rdName = "rd_" + tag, foName = "fo_" + tag, seqName = "seq_" + tag;
        auto node = [](const std::string& name, const char* kind) {
            Value n = Value::object();
            n.set("name", Value::string(name));
            n.set("kind", Value::string(kind));
            return n;
        };
        Value rd = node(rdName, "music.read");
        Value name = Value::object();
        name.set("Name", Value::string(s.name));
        rd.set("set", name);
        Value args = Value::object();
        args.set("op", Value::string("build"));
        args.set("nodes", Value::array({rd, node(foName, "music.form"), node(seqName, "music.map_form")}));
        args.set("links", Value::array({Value::string(rdName + ".Events -> " + foName + ".Events"), Value::string(rdName + ".Bars -> " + foName + ".Bars"),
                                        Value::string(foName + ".Sections -> " + seqName + ".Sections")}));
        args.set("bake", Value::array({Value::string(seqName)}));
        args.set("out", Value::string("Masses"));
        Value call = Value::object();
        call.set("tool", Value::string("nodes"));
        call.set("arguments", args);
        call.set("makes", Value::string("one mass a section in order along x (Beat Length 1000 a beat), sized by its intensity: the same music the same size, the "
                                        "most intense the largest. To change it: nodes op=set id=" + seqName + " port=\"Beat Length\" value=1500 (or Width, Height, "
                                        "Gap, Size By), then nodes op=bake ids=[\"" + seqName + "\"] out=Masses replace=true"));
        o.set("start", call);
    }
    o.set("text", Value::string(structureText(s, st)));
    return json::write(o);
}

}  // namespace dn::music

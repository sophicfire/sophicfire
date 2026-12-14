// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Scores written by hand for the music tests (cards 64A-64E; docs/commands/batch64_music_space.md). Public-domain
// notes encoded here, nothing downloaded.
#include <string>

namespace dn_test_music {

// Bach, Prelude in C major BWV 846 (public domain): the five notes of each bar's chord, lowest first, bars 1-32 of 35
// (card 64E; examples/batch64/make_scores.py writes the same table to examples/batch64/bwv846.musicxml).
inline constexpr int kBwv846Bars = 32;
inline constexpr int kBwv846Chords[kBwv846Bars][5] = {
    {60, 64, 67, 72, 76}, {60, 62, 69, 74, 77}, {59, 62, 67, 74, 77}, {60, 64, 67, 72, 76},  // 1-4   C  Dm7/C  G7/B  C
    {60, 64, 69, 76, 81}, {60, 62, 66, 69, 74}, {59, 62, 67, 74, 79}, {59, 60, 64, 67, 72},  // 5-8
    {57, 60, 64, 67, 72}, {50, 57, 62, 66, 72}, {55, 59, 62, 67, 71}, {55, 58, 64, 67, 73},  // 9-12
    {53, 57, 62, 69, 74}, {53, 56, 62, 65, 71}, {52, 55, 60, 67, 72}, {52, 53, 57, 60, 65},  // 13-16
    {50, 53, 57, 60, 65}, {43, 50, 55, 59, 65}, {48, 52, 55, 60, 64}, {48, 55, 58, 60, 64},  // 17-20
    {41, 53, 57, 60, 64}, {42, 48, 57, 60, 63}, {44, 53, 59, 60, 62}, {43, 53, 55, 59, 62},  // 21-24
    {43, 52, 55, 60, 64}, {43, 50, 55, 60, 65}, {43, 50, 55, 59, 65}, {43, 51, 57, 60, 66},  // 25-28 the dominant pedal
    {43, 52, 55, 60, 67}, {43, 50, 55, 60, 65}, {43, 50, 55, 59, 65}, {36, 48, 55, 58, 64},  // 29-32
};

// BWV 846 bars 1-count encoded from its notes as MusicXML: each half bar is one chord broken as sixteenths. Upper staff
// (voice 1): an eighth rest, then the top three notes twice. Lower staff: the lowest note held a half (voice 5), the
// second a dotted eighth tied to a quarter after a sixteenth rest (voice 6).
inline std::string bwv846Bars(int count, const std::string& title)
{
    if (count > kBwv846Bars) count = kBwv846Bars;
    auto pitchXml = [](int midi) {
        static const char* const names[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
        static const int alters[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
        std::string s = "<pitch><step>" + std::string(names[midi % 12]) + "</step>";
        if (alters[midi % 12]) s += "<alter>1</alter>";
        return s + "<octave>" + std::to_string(midi / 12 - 1) + "</octave></pitch>";
    };
    auto note = [&](int midi, int dur, int voice, const char* extra = "") {
        return "<note>" + pitchXml(midi) + "<duration>" + std::to_string(dur) + "</duration>" + extra + "<voice>" + std::to_string(voice) + "</voice></note>";
    };
    auto rest = [](int dur, int voice) { return "<note><rest/><duration>" + std::to_string(dur) + "</duration><voice>" + std::to_string(voice) + "</voice></note>"; };
    std::string xml = R"(<?xml version="1.0"?><score-partwise version="4.0"><work><work-title>)" + title + R"(</work-title></work>
<part-list><score-part id="P1"><part-name>Clavier</part-name></score-part></part-list><part id="P1">)";
    for (int b = 0; b < count; ++b) {
        const int* c = kBwv846Chords[b];
        xml += "<measure number=\"" + std::to_string(b + 1) + "\">";
        if (b == 0) xml += "<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes><sound tempo=\"66\"/>";
        for (int half = 0; half < 2; ++half) {
            // divisions 4: a sixteenth is 1.
            xml += rest(2, 1);
            for (int k = 0; k < 2; ++k) xml += note(c[2], 1, 1) + note(c[3], 1, 1) + note(c[4], 1, 1);
            xml += "<backup><duration>8</duration></backup>" + note(c[0], 8, 5);
            xml += "<backup><duration>8</duration></backup>" + rest(1, 6) + note(c[1], 3, 6, "<tie type=\"start\"/>") + note(c[1], 4, 6, "<tie type=\"stop\"/>");
        }
        xml += "</measure>";
    }
    return xml + "</part></score-partwise>";
}

// Bars 1-4 (cards 64A-64D).
inline std::string bwv846Bars1to4() { return bwv846Bars(4, "Praeludium I (BWV 846), bars 1-4"); }

}  // namespace dn_test_music

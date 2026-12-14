// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): the MIDI and MusicXML readers, the event list, broken
// files, the 3dm round trip, ReadMusic and the music nodes (core/Music.h, core/nodes/KindsMusic.cpp). Every score here is
// written in this file: MIDI bytes built note by note, MusicXML as text, and the opening bars of Bach's C major prelude
// (BWV 846, public domain) encoded from its notes. No downloaded file.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Music.h"
#include "core/NamedItems.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "music_scores_by_hand.h"
#include "opennurbs.h"
#include "opennurbs_zlib.h"
#include "testing.h"

using dn::music::Event;
using dn::music::Score;

namespace {

namespace fs = std::filesystem;

fs::path scratch(const char* name)
{
    const fs::path d = fs::temp_directory_path() / "dnurbs_music_64a";
    fs::create_directories(d);
    return d / name;
}

void writeFile(const fs::path& p, const std::string& bytes)
{
    std::ofstream f(p, std::ios::binary);
    f.write(bytes.data(), std::streamsize(bytes.size()));
}

// ---- MIDI bytes, built by hand --------------------------------------------------------------------------------------

std::string vlq(std::uint32_t v)
{
    std::string out(1, char(v & 0x7F));
    while (v >>= 7) out.insert(out.begin(), char(0x80 | (v & 0x7F)));
    return out;
}
std::string be32(std::uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }
std::string be16(unsigned v) { return {char(v >> 8), char(v)}; }
std::string bytes(std::initializer_list<int> b)
{
    std::string s;
    for (int c : b) s += char(c);
    return s;
}
std::string chunk(const char* type, const std::string& body) { return std::string(type, 4) + be32(std::uint32_t(body.size())) + body; }
std::string header(unsigned format, unsigned tracks, unsigned ppq) { return chunk("MThd", be16(format) + be16(tracks) + be16(ppq)); }

// A track's events: (delta, raw bytes) pairs.
struct Track {
    std::string body;
    Track& at(std::uint32_t delta, const std::string& raw)
    {
        body += vlq(delta) + raw;
        return *this;
    }
    Track& end(std::uint32_t delta = 0) { return at(delta, bytes({0xFF, 0x2F, 0x00})); }
    std::string chunk() const { return ::chunk("MTrk", body); }
};
std::string meta(int type, const std::string& data) { return bytes({0xFF, type}) + vlq(std::uint32_t(data.size())) + data; }

// The test piece (card 64A's checks), three bars at 480 ticks a quarter:
//   conductor: tempo 120, 4/4, G major at 0; at bar 3 (tick 3840) 3/4 and tempo 60.
//   Melody (channel 1): C5 q | rest q | E5+G5 h (a chord) || D5 h (written as two tied quarters) | rest q | E5 q tied over the
//   bar line to || E5 q | rest q | F#5 q.  Running status, note-on velocity 0 and 0x80 note-offs all used.
//   Bass (channel 2, velocity 70): G3 w || rest h | B2 h || G2 dotted h.
std::string testMidi()
{
    Track c;
    c.at(0, meta(0x51, bytes({0x07, 0xA1, 0x20})))  // 500000 us a quarter
        .at(0, meta(0x58, bytes({4, 2, 24, 8})))
        .at(0, meta(0x59, bytes({1, 0})))
        .at(3840, meta(0x58, bytes({3, 2, 24, 8})))
        .at(0, meta(0x51, bytes({0x0F, 0x42, 0x40})))  // 1000000 us
        .end(1440);
    Track m;
    m.at(0, meta(0x03, "Melody"))
        .at(0, bytes({0x90, 72, 90}))
        .at(480, bytes({72, 0}))         // running status, velocity 0: off
        .at(480, bytes({76, 90}))
        .at(0, bytes({79, 90}))
        .at(960, bytes({0x80, 76, 64}))
        .at(0, bytes({79, 64}))          // running status on 0x80
        .at(0, bytes({0x90, 74, 90}))
        .at(960, bytes({0x80, 74, 0}))
        .at(480, bytes({0x90, 76, 90}))
        .at(960, bytes({76, 0}))
        .at(480, bytes({78, 90}))
        .at(480, bytes({78, 0}))
        .end();
    Track b;
    b.at(0, meta(0x03, "Bass"))
        .at(0, bytes({0x91, 55, 70}))
        .at(1920, bytes({0x81, 55, 0}))
        .at(960, bytes({0x91, 47, 70}))
        .at(960, bytes({47, 0}))
        .at(0, bytes({43, 70}))
        .at(1440, bytes({43, 0}))
        .end();
    return header(1, 3, 480) + c.chunk() + m.chunk() + b.chunk();
}

// The same piece as format 0: one track, the parts by channel.
std::string testMidiFormat0()
{
    Track t;
    t.at(0, meta(0x51, bytes({0x07, 0xA1, 0x20})))
        .at(0, meta(0x58, bytes({4, 2, 24, 8})))
        .at(0, meta(0x59, bytes({1, 0})))
        .at(0, bytes({0x90, 72, 90}))
        .at(0, bytes({0x91, 55, 70}))
        .at(480, bytes({0x90, 72, 0}))
        .at(480, bytes({76, 90}))
        .at(0, bytes({79, 90}))
        .at(960, bytes({76, 0}))
        .at(0, bytes({79, 0}))
        .at(0, bytes({74, 90}))
        .at(0, bytes({0x91, 55, 0}))
        .at(960, bytes({0x90, 74, 0}))
        .at(0, bytes({0x91, 47, 70}))
        .at(480, bytes({0x90, 76, 90}))
        .at(480, meta(0x58, bytes({3, 2, 24, 8})))
        .at(0, meta(0x51, bytes({0x0F, 0x42, 0x40})))
        .at(0, bytes({0x91, 47, 0}))
        .at(0, bytes({43, 70}))
        .at(480, bytes({0x90, 76, 0}))
        .at(480, bytes({78, 90}))
        .at(480, bytes({78, 0}))
        .at(0, bytes({0x91, 43, 0}))
        .end();
    return header(0, 1, 480) + t.chunk();
}

// The same piece in MusicXML (divisions 2: a quarter is 2).
const char* const kTestXml = R"XML(<?xml version="1.0" encoding="UTF-8" standalone="no"?>
<!DOCTYPE score-partwise PUBLIC "-//Recordare//DTD MusicXML 4.0 Partwise//EN" "http://www.musicxml.org/dtds/partwise.dtd">
<score-partwise version="4.0">
  <!-- written for the card 64A test -->
  <part-list>
    <score-part id="P1"><part-name>Melody</part-name></score-part>
    <score-part id="P2"><part-name>Bass</part-name></score-part>
  </part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>2</divisions><key><fifths>1</fifths><mode>major</mode></key>
        <time><beats>4</beats><beat-type>4</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>
      <direction placement="above"><direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>120</per-minute></metronome></direction-type>
        <sound tempo="120"/></direction>
      <note><pitch><step>C</step><octave>5</octave></pitch><duration>2</duration><voice>1</voice><type>quarter</type></note>
      <note><rest/><duration>2</duration><voice>1</voice><type>quarter</type></note>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice><type>half</type></note>
      <note><chord/><pitch><step>G</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice><type>half</type></note>
    </measure>
    <measure number="2">
      <note><pitch><step>D</step><octave>5</octave></pitch><duration>2</duration><tie type="start"/><voice>1</voice><type>quarter</type>
        <notations><tied type="start"/></notations></note>
      <note><pitch><step>D</step><octave>5</octave></pitch><duration>2</duration><tie type="stop"/><voice>1</voice><type>quarter</type>
        <notations><tied type="stop"/></notations></note>
      <note><rest/><duration>2</duration><voice>1</voice></note>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>2</duration><tie type="start"/><voice>1</voice></note>
    </measure>
    <measure number="3">
      <attributes><time><beats>3</beats><beat-type>4</beat-type></time></attributes>
      <direction><direction-type><words>Adagio &amp; calmo</words></direction-type><sound tempo="60"/></direction>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>2</duration><tie type="stop"/><voice>1</voice></note>
      <note><rest/><duration>2</duration><voice>1</voice></note>
      <note><pitch><step>F</step><alter>1</alter><octave>5</octave></pitch><duration>2</duration><voice>1</voice></note>
    </measure>
  </part>
  <part id="P2">
    <measure number="1">
      <attributes><divisions>2</divisions><key><fifths>1</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <note dynamics="77.78"><pitch><step>G</step><octave>3</octave></pitch><duration>8</duration><voice>1</voice></note>
    </measure>
    <measure number="2">
      <note><rest/><duration>4</duration><voice>1</voice></note>
      <note dynamics="77.78"><pitch><step>B</step><octave>2</octave></pitch><duration>4</duration><voice>1</voice></note>
    </measure>
    <measure number="3">
      <attributes><time><beats>3</beats><beat-type>4</beat-type></time></attributes>
      <note dynamics="77.78"><pitch><step>G</step><octave>2</octave></pitch><duration>6</duration><voice>1</voice></note>
    </measure>
  </part>
</score-partwise>
)XML";

// The table worked out by hand (start, duration, pitch, velocity, part, voice, bar, beat, seconds, seconds long). 120 bpm
// for bars 1-2 (half a second a beat), 60 from bar 3 (beat 8, 4 s in).
struct Expect {
    double start, dur;
    int pitch, vel, part, voice, bar;
    double beat, sec, secLen;
};
const std::vector<Expect>& expected()
{
    static const std::vector<Expect> e = {
        {0, 1, 72, 90, 1, 1, 1, 0, 0, 0.5},   {0, 4, 55, 70, 2, 1, 1, 0, 0, 2},     {1, 1, -1, 0, 1, 1, 1, 1, 0.5, 0.5},
        {2, 2, 76, 90, 1, 1, 1, 2, 1, 1},     {2, 2, 79, 90, 1, 1, 1, 2, 1, 1},     {4, 2, 74, 90, 1, 1, 2, 0, 2, 1},
        {4, 2, -1, 0, 2, 1, 2, 0, 2, 1},      {6, 1, -1, 0, 1, 1, 2, 2, 3, 0.5},    {6, 2, 47, 70, 2, 1, 2, 2, 3, 1},
        {7, 2, 76, 90, 1, 1, 2, 3, 3.5, 1.5}, {8, 3, 43, 70, 2, 1, 3, 0, 4, 3},     {9, 1, -1, 0, 1, 1, 3, 1, 5, 1},
        {10, 1, 78, 90, 1, 1, 3, 2, 6, 1}};
    return e;
}

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

bool matchesHand(const Score& s, const char* what)
{
    const auto& e = expected();
    bool ok = s.events.size() == e.size();
    if (!ok) std::printf("  %s: %zu events, by hand %zu\n", what, s.events.size(), e.size());
    for (size_t i = 0; ok && i < e.size(); ++i) {
        const Event& v = s.events[i];
        const Expect& x = e[i];
        const bool same = near(v.start, x.start) && near(v.duration, x.dur) && v.pitch == x.pitch && v.velocity == x.vel && v.part == x.part &&
                          v.voice == x.voice && v.bar == x.bar && near(v.beat, x.beat) && near(v.seconds, x.sec) && near(v.secondsLength, x.secLen);
        if (!same)
            std::printf("  %s event %zu: start %g dur %g pitch %d vel %d part %d voice %d bar %d beat %g sec %g len %g\n", what, i, v.start, v.duration,
                        v.pitch, v.velocity, v.part, v.voice, v.bar, v.beat, v.seconds, v.secondsLength);
        ok = ok && same;
    }
    return ok;
}

bool sameTable(const Score& a, const Score& b)
{
    if (a.events.size() != b.events.size()) return false;
    for (size_t i = 0; i < a.events.size(); ++i) {
        const Event &x = a.events[i], &y = b.events[i];
        if (!near(x.start, y.start) || !near(x.duration, y.duration) || x.pitch != y.pitch || x.velocity != y.velocity || x.part != y.part ||
            x.voice != y.voice || x.bar != y.bar || !near(x.beat, y.beat) || !near(x.seconds, y.seconds) || !near(x.secondsLength, y.secondsLength))
            return false;
    }
    if (a.bars.size() != b.bars.size()) return false;
    for (size_t i = 0; i < a.bars.size(); ++i)
        if (!near(a.bars[i].start, b.bars[i].start) || !near(a.bars[i].length, b.bars[i].length) || a.bars[i].numerator != b.bars[i].numerator ||
            a.bars[i].denominator != b.bars[i].denominator)
            return false;
    if (a.times.size() != b.times.size() || a.keys.size() != b.keys.size() || a.tempos.size() != b.tempos.size()) return false;
    for (size_t i = 0; i < a.tempos.size(); ++i)
        if (!near(a.tempos[i].start, b.tempos[i].start) || !near(a.tempos[i].bpm, b.tempos[i].bpm) || a.tempos[i].bar != b.tempos[i].bar) return false;
    for (size_t i = 0; i < a.times.size(); ++i)
        if (!near(a.times[i].start, b.times[i].start) || a.times[i].numerator != b.times[i].numerator || a.times[i].bar != b.times[i].bar) return false;
    for (size_t i = 0; i < a.keys.size(); ++i)
        if (a.keys[i].fifths != b.keys[i].fifths || a.keys[i].minor != b.keys[i].minor) return false;
    return true;
}

void checkChanges(const Score& s)
{
    CHECK(s.bars.size() == 3);
    if (s.bars.size() == 3) {
        CHECK(near(s.bars[0].start, 0) && near(s.bars[0].length, 4) && s.bars[0].numerator == 4);
        CHECK(near(s.bars[1].start, 4) && near(s.bars[1].length, 4));
        CHECK(near(s.bars[2].start, 8) && near(s.bars[2].length, 3) && s.bars[2].numerator == 3 && s.bars[2].denominator == 4);
    }
    CHECK(s.times.size() == 2 && s.times.back().bar == 3 && near(s.times.back().start, 8));
    CHECK(s.tempos.size() == 2 && near(s.tempos[0].bpm, 120) && near(s.tempos[1].bpm, 60) && s.tempos[1].bar == 3 && near(s.tempos[1].seconds, 4));
    CHECK(s.keys.size() == 1 && s.keys[0].fifths == 1 && !s.keys[0].minor);
    CHECK(near(s.length, 11) && near(s.lengthSeconds, 7));
    CHECK(s.noteCount() == 9 && s.restCount() == 4);
    CHECK(s.parts.size() == 2 && s.parts[0].name == "Melody" && s.parts[1].name == "Bass");
}

// A zip of one or more files (stored, or deflated raw) with correct checksums: an .mxl.
std::string zip(const std::vector<std::pair<std::string, std::string>>& files, bool packed)
{
    auto le16 = [](unsigned v) { return std::string{char(v), char(v >> 8)}; };
    auto le32 = [](std::uint32_t v) { return std::string{char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; };
    std::string out, central;
    for (const auto& [name, data] : files) {
        const std::uint32_t crc = std::uint32_t(crc32(0L, reinterpret_cast<const Bytef*>(data.data()), uInt(data.size())));
        std::string body = data;
        unsigned method = 0;
        if (packed) {
            z_stream zs;
            std::memset(&zs, 0, sizeof zs);
            deflateInit2(&zs, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            body.assign(deflateBound(&zs, uLong(data.size())) + 16, '\0');
            zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.data()));
            zs.avail_in = uInt(data.size());
            zs.next_out = reinterpret_cast<Bytef*>(body.data());
            zs.avail_out = uInt(body.size());
            deflate(&zs, Z_FINISH);
            body.resize(zs.total_out);
            deflateEnd(&zs);
            method = 8;
        }
        const std::uint32_t offset = std::uint32_t(out.size());
        out += le32(0x04034b50) + le16(20) + le16(0) + le16(method) + le16(0) + le16(0) + le32(crc) + le32(std::uint32_t(body.size())) +
               le32(std::uint32_t(data.size())) + le16(unsigned(name.size())) + le16(0) + name + body;
        central += le32(0x02014b50) + le16(20) + le16(20) + le16(0) + le16(method) + le16(0) + le16(0) + le32(crc) + le32(std::uint32_t(body.size())) +
                   le32(std::uint32_t(data.size())) + le16(unsigned(name.size())) + le16(0) + le16(0) + le16(0) + le16(0) + le32(0) + le32(offset) + name;
    }
    const std::uint32_t cdOff = std::uint32_t(out.size());
    out += central;
    out += le32(0x06054b50) + le16(0) + le16(0) + le16(unsigned(files.size())) + le16(unsigned(files.size())) + le32(std::uint32_t(central.size())) +
           le32(cdOff) + le16(0);
    return out;
}

const char* const kContainer = R"(<?xml version="1.0" encoding="UTF-8"?>
<container><rootfiles><rootfile full-path="score/piece.musicxml" media-type="application/vnd.recordare.musicxml+xml"/></rootfiles></container>)";

}  // namespace

TEST(music_64a_1_midi_by_hand)
{
    Score s;
    std::string why;
    const bool ok = dn::music::readMidi(testMidi(), s, why);
    if (!ok) std::printf("  %s\n", why.c_str());
    CHECK(ok);
    CHECK(s.format == "midi" && s.midiFormat == 1 && s.ticksPerQuarter == 480);
    CHECK(matchesHand(s, "MIDI format 1"));
    checkChanges(s);
    for (const std::string& n : s.notes) std::printf("  (note: %s)\n", n.c_str());
    CHECK(s.notes.empty());
    // Format 0: the parts by channel, the same table (the parts named by channel).
    Score z;
    const bool ok0 = dn::music::readMidi(testMidiFormat0(), z, why);
    if (!ok0) std::printf("  %s\n", why.c_str());
    CHECK(ok0 && z.midiFormat == 0);
    CHECK(matchesHand(z, "MIDI format 0"));
    CHECK(z.parts.size() == 2 && z.parts[0].name == "Channel 1" && z.parts[1].name == "Channel 2");
    std::printf("  %s\n", dn::music::summary(s).c_str());
}

TEST(music_64a_2_musicxml_by_hand_and_same_as_midi)
{
    Score x, m;
    std::string why;
    const bool ok = dn::music::readMusicXml(kTestXml, x, why);
    if (!ok) std::printf("  %s\n", why.c_str());
    CHECK(ok);
    CHECK(matchesHand(x, "MusicXML"));
    checkChanges(x);
    for (const std::string& n : x.notes) std::printf("  (note: %s)\n", n.c_str());
    CHECK(dn::music::readMidi(testMidi(), m, why));
    CHECK(sameTable(x, m));  // the same music in both formats: the same event table, bars and changes
    CHECK(x.bars[2].label == "3");
    // .mxl: stored and deflated, the score named by META-INF/container.xml.
    for (bool packed : {false, true}) {
        Score z;
        const bool okz = dn::music::readMusic(zip({{"META-INF/container.xml", kContainer}, {"score/piece.musicxml", kTestXml}}, packed), "piece.mxl", z, why);
        if (!okz) std::printf("  mxl: %s\n", why.c_str());
        CHECK(okz && sameTable(z, x) && z.source == "piece.mxl");
    }
    // No container: the first .musicxml.
    Score z2;
    CHECK(dn::music::readMusic(zip({{"piece.musicxml", kTestXml}}, true), "plain.mxl", z2, why) && sameTable(z2, x));
    // By file, the format from its bytes.
    const fs::path mid = scratch("piece.mid"), xml = scratch("piece.musicxml");
    writeFile(mid, testMidi());
    writeFile(xml, kTestXml);
    Score fm, fx;
    CHECK(dn::music::readMusicFile(mid.string(), fm, why) && fm.name == "piece" && fm.source == "piece.mid" && sameTable(fm, x));
    CHECK(dn::music::readMusicFile(xml.string(), fx, why) && sameTable(fx, x));
}

TEST(music_64a_3_voices_pickup_grace)
{
    // One part, two voices (backup), a pickup measure (implicit, number 0, one beat), a grace note, <forward>, a chord in
    // voice 2, a key change to A minor and a rest of a whole measure. divisions 4.
    const char* xml = R"(<score-partwise><part-list><score-part id="P1"><part-name>Piano</part-name></score-part></part-list>
<part id="P1">
 <measure number="0" implicit="yes">
  <attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>2</beats><beat-type>4</beat-type></time></attributes>
  <note><pitch><step>G</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice></note>
 </measure>
 <measure number="1">
  <note><grace/><pitch><step>B</step><octave>4</octave></pitch><voice>1</voice></note>
  <note><pitch><step>C</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice></note>
  <note><pitch><step>D</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice></note>
  <backup><duration>8</duration></backup>
  <note><rest/><duration>2</duration><voice>2</voice></note>
  <note><rest/><duration>2</duration><voice>2</voice></note>
  <note><pitch><step>E</step><octave>4</octave></pitch><duration>4</duration><voice>2</voice></note>
  <note><chord/><pitch><step>B</step><alter>-1</alter><octave>3</octave></pitch><duration>4</duration><voice>2</voice></note>
 </measure>
 <measure number="2">
  <attributes><key><fifths>0</fifths><mode>minor</mode></key></attributes>
  <note><pitch><step>A</step><octave>4</octave></pitch><duration>2</duration><voice>1</voice></note>
  <forward><duration>2</duration></forward>
  <note><pitch><step>A</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice></note>
  <backup><duration>8</duration></backup>
  <note><rest measure="yes"/><duration>8</duration><voice>2</voice></note>
 </measure>
</part></score-partwise>)";
    Score s;
    std::string why;
    const bool ok = dn::music::readMusicXml(xml, s, why);
    if (!ok) std::printf("  %s\n", why.c_str());
    CHECK(ok);
    CHECK(s.bars.size() == 3);
    if (s.bars.size() != 3) return;
    CHECK(s.bars[0].label == "0" && near(s.bars[0].length, 1) && near(s.bars[1].start, 1) && near(s.bars[1].length, 2) && near(s.bars[2].start, 3));
    // By hand: G4 0+1 (bar 1, voice 1); bar 2: C5 1+1, D5 2+1 (voice 1), rest 1+1 (voice 2: two eighth rests joined), Bb3 and
    // E4 2+1 (voice 2, a chord); bar 3: A4 3+0.5, A4 4+1 (voice 1, after a forward), rest 3+2 (voice 2).
    struct E {
        double start, dur;
        int pitch, voice, bar;
        double beat;
    };
    const std::vector<E> want = {{0, 1, 67, 1, 1, 0},  {1, 1, 72, 1, 2, 0},  {1, 1, -1, 2, 2, 0}, {2, 1, 74, 1, 2, 1},
                                 {2, 1, 58, 2, 2, 1},  {2, 1, 64, 2, 2, 1},  {3, 0.5, 69, 1, 3, 0}, {3, 2, -1, 2, 3, 0},
                                 {4, 1, 69, 1, 3, 1}};
    CHECK(s.events.size() == want.size());
    for (size_t i = 0; i < want.size() && i < s.events.size(); ++i) {
        const Event& e = s.events[i];
        const bool same = near(e.start, want[i].start) && near(e.duration, want[i].dur) && e.pitch == want[i].pitch && e.voice == want[i].voice &&
                          e.bar == want[i].bar && near(e.beat, want[i].beat);
        if (!same) std::printf("  event %zu: %g %g %d v%d bar %d beat %g\n", i, e.start, e.duration, e.pitch, e.voice, e.bar, e.beat);
        CHECK(same);
    }
    CHECK(s.keys.size() == 2 && s.keys[1].minor && s.keys[1].bar == 3);
    bool graceSaid = false;
    for (const std::string& n : s.notes) graceSaid = graceSaid || n.find("1 grace notes left out") != std::string::npos;
    CHECK(graceSaid);
    // Filtering by voice, bars and pitch.
    dn::music::Filter f;
    f.voice = 2;
    CHECK(dn::music::filtered(s, f).size() == 4);
    f = {};
    f.barFrom = 2;
    f.barTo = 2;
    CHECK(dn::music::filtered(s, f).size() == 5);
    f.pitchMin = 60;
    CHECK(dn::music::filtered(s, f).size() == 3);  // C5, D5, E4 (rests out with a pitch range)
    f = {};
    f.rests = false;
    CHECK(dn::music::filtered(s, f).size() == 7);
}

TEST(music_64a_4_bwv846_opening)
{
    // Bach, Prelude in C major BWV 846 (public domain), bars 1-4, encoded from its notes (tests/music_scores_by_hand.h).
    const std::string xml = dn_test_music::bwv846Bars1to4();
    Score s;
    std::string why;
    const bool ok = dn::music::readMusicXml(xml, s, why);
    if (!ok) std::printf("  %s\n", why.c_str());
    CHECK(ok);
    // Per bar 16 notes (6 + 1 + 1 a half) and 4 rests; the tied second note one event of 1.75 beats.
    CHECK(s.bars.size() == 4 && s.noteCount() == 64 && s.restCount() == 16);
    int tied = 0, held = 0;
    for (const Event& e : s.events) {
        if (e.voice == 6 && !e.rest()) tied += near(e.duration, 1.75) && near(std::fmod(e.beat, 2.0), 0.25);
        if (e.voice == 5) held += near(e.duration, 2);
    }
    CHECK(tied == 8 && held == 8);
    // Bar 3's lowest note B3 (59) on beats 0 and 2; the highest note of the four bars F5 (77) in bars 2 and 3.
    int b3 = 0, f5 = 0;
    for (const Event& e : s.events) {
        b3 += e.bar == 3 && e.pitch == 59 && (near(e.beat, 0) || near(e.beat, 2));
        f5 += e.pitch == 77 && (e.bar == 2 || e.bar == 3);
    }
    CHECK(b3 == 2 && f5 == 8);
    CHECK(s.tempos.size() == 1 && near(s.tempos[0].bpm, 66) && std::abs(s.lengthSeconds - 16 * 60.0 / 66) < 1e-9);
    std::printf("  %s\n", dn::music::summary(s).c_str());
}

TEST(music_64a_5_broken_files)
{
    std::string why;
    Score s;
    auto fails = [&](const std::string& bytes, const char* name, const char* says) {
        why.clear();
        const bool ok = dn::music::readMusic(bytes, name, s, why);
        const bool said = why.find(says) != std::string::npos;
        if (ok || !said) std::printf("  %s: %s (wanted \"%s\")\n", name, ok ? "read" : why.c_str(), says);
        CHECK(!ok && said);
    };
    const std::string good = testMidi();
    fails("", "empty.mid", "empty");
    fails("hello", "text.mid", "Not a MIDI file, MusicXML or .mxl");
    fails(good.substr(0, 11), "short-header.mid", "header chunk is cut off");
    fails(header(2, 1, 480) + Track().end().chunk(), "format2.mid", "format 2");
    fails(header(1, 1, 0xE728) + Track().end().chunk(), "smpte.mid", "SMPTE");
    // A track cut short: the chunk says more than the file has.
    fails(good.substr(0, good.size() - 7), "truncated.mid", "is cut off: its chunk says");
    // Variable-length quantities: five bytes; one that runs off the end of the track.
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x81, 0x81, 0x81, 0x81, 0x00, 0x90, 60, 64})), "vlq5.mid", "more than 4 bytes");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0x90, 60, 64, 0x81})), "vlqend.mid", "variable-length number runs past the end");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0xFF, 0x51, 0x83})), "metalen.mid", "is cut off");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0xFF, 0x03, 0x20, 'a'})), "metalong.mid", "says 32 bytes");
    // Running status with no status; a status byte where a data byte belongs; a system message.
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 60, 64})), "nostatus.mid", "no status before it");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0x90, 60, 0x90})), "databyte.mid", "data byte of 90");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0xF2, 0, 0})), "sysmsg.mid", "system message");
    fails(header(0, 1, 96) + chunk("MTrk", bytes({0x00, 0x90, 60})), "midmsg.mid", "in the middle of a message");
    fails(header(0, 1, 96), "notracks.mid", "no tracks");
    // MusicXML.
    fails("<score-partwise><part id=\"P1\"><measure></part></score-partwise>", "mismatch.musicxml", "</part> closes <measure>");
    fails("<score-partwise><part id=\"P1\"><measure>", "open.musicxml", "never closed");
    fails("<score-timewise/>", "timewise.musicxml", "timewise");
    fails("<html><body/></html>", "page.xml", "not <score-partwise>");
    fails("<score-partwise><part-list/></score-partwise>", "noparts.musicxml", "no <part>");
    fails("<score-partwise><part id=\"P1\"><measure><note><pitch><step>C</step><octave>4</octave></pitch></note></measure></part></score-partwise>",
          "nodur.musicxml", "no <duration>");
    fails("<score-partwise><part id=\"P1\"><measure><note><pitch><step>H</step><octave>4</octave></pitch><duration>1</duration></note></measure></part></score-partwise>",
          "badstep.musicxml", "step \"H\"");
    fails("<score-partwise><part id=\"P1\"><measure><attributes><divisions>0</divisions></attributes></measure></part></score-partwise>",
          "divisions.musicxml", "divisions");
    fails("<score-partwise a=1/>", "attr.musicxml", "not in quotes");
    // .mxl: cut off, damaged, empty of a score.
    const std::string mxl = zip({{"META-INF/container.xml", kContainer}, {"score/piece.musicxml", kTestXml}}, true);
    fails(mxl.substr(0, mxl.size() / 2), "cut.mxl", "cut off");
    std::string damaged = mxl;
    damaged[60] = char(damaged[60] ^ 0x55);
    fails(damaged, "damaged.mxl", ".mxl entry");
    fails(zip({{"readme.txt", "hello"}}, false), "noscore.mxl", "holds no MusicXML");
    // A file that is not there.
    CHECK(!dn::music::readMusicFile("/nonexistent/dir/x.mid", s, why) && why.find("There is no file") != std::string::npos);

    // Never a crash: every cut of the good files, and bytes changed at random (each either read or refused with a reason).
    int refused = 0, read = 0;
    for (size_t n = 0; n < good.size(); ++n) {
        why.clear();
        if (dn::music::readMusic(good.substr(0, n), "cut.mid", s, why)) ++read;
        else {
            ++refused;
            CHECK(!why.empty());
        }
    }
    const std::string xmlText = kTestXml;
    for (size_t n = 0; n < xmlText.size(); n += 3) {
        why.clear();
        if (dn::music::readMusic(xmlText.substr(0, n), "cut.musicxml", s, why)) ++read;
        else {
            ++refused;
            CHECK(!why.empty());
        }
    }
    std::mt19937 rng(64);
    for (int round = 0; round < 3000; ++round) {
        std::string b = round % 3 == 0 ? good : round % 3 == 1 ? xmlText : mxl;
        const int flips = 1 + int(rng() % 4);
        for (int k = 0; k < flips; ++k) b[rng() % b.size()] = char(rng() & 0xFF);
        why.clear();
        if (dn::music::readMusic(b, "random", s, why)) ++read;
        else {
            ++refused;
            CHECK(!why.empty());
        }
    }
    std::printf("  cut and changed files: %d refused with a reason, %d still read\n", refused, read);
}

TEST(music_64a_6_document_and_3dm)
{
    dn::Document doc;
    Score x;
    std::string why;
    CHECK(dn::music::readMusicXml(kTestXml, x, why));
    x.name = "test piece";
    x.source = "piece.musicxml";
    dn::music::keepScore(doc, x, "ReadMusic");
    CHECK(dn::music::scoreNames(doc) == std::vector<std::string>{"test piece"});
    Score back;
    CHECK(dn::music::findScore(doc, "test piece", back) && sameTable(back, x) && back.source == "piece.musicxml");
    CHECK(back.bars.size() == 3 && back.bars[0].label == "1" && back.parts.size() == 2 && back.parts[1].name == "Bass");
    // The same name again replaces; undo puts the first back, undo again leaves none.
    Score y = x;
    y.events.resize(3);
    dn::music::keepScore(doc, y, "ReadMusic");
    CHECK(dn::music::scoreNames(doc).size() == 1 && dn::music::findScore(doc, "test piece", back) && back.events.size() == 3);
    doc.undo();
    CHECK(dn::music::findScore(doc, "test piece", back) && back.events.size() == x.events.size());
    doc.undo();
    CHECK(dn::music::scoreNames(doc).empty());
    doc.redo();
    // Saved in the 3dm and read back.
    Score m;
    CHECK(dn::music::readMidi(testMidi(), m, why));
    m.name = "midi piece";
    dn::music::keepScore(doc, m, "ReadMusic");
    const fs::path file = scratch("music_64a.3dm");
    CHECK(dn::write3dm(doc, file.string(), &why));
    dn::Document again;
    CHECK(dn::read3dm(again, file.string(), &why));
    CHECK((dn::music::scoreNames(again) == std::vector<std::string>{"test piece", "midi piece"}));
    Score a, b;
    CHECK(dn::music::findScore(again, "test piece", a) && sameTable(a, x));
    CHECK(dn::music::findScore(again, "midi piece", b) && sameTable(b, m) && b.format == "midi" && b.ticksPerQuarter == 480);
    // Kept under our own key.
    bool plain = false;
    CHECK(dn::documentTextValue(again, dn::music::kDocumentKey, &plain).size() > 100 && plain);
    // A file without music opens as before.
    dn::Document none;
    const fs::path file2 = scratch("no_music_64a.3dm");
    CHECK(dn::write3dm(none, file2.string(), &why));
    dn::Document none2;
    CHECK(dn::read3dm(none2, file2.string(), &why) && dn::music::scoreNames(none2).empty());
    // Removed.
    CHECK(dn::music::removeScore(again, "test piece", "x") && dn::music::scoreNames(again).size() == 1);
}

TEST(music_64a_7_read_music_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const fs::path xml = scratch("bach two.musicxml");
    writeFile(xml, kTestXml);
    // Path in quotes (it has a space), a name of its own.
    run.holdOptions({{"Name", "melody"}});
    run.start("ReadMusic");
    run.typed("\"" + xml.string() + "\"");
    if (run.active()) run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(said.find("Read: melody (musicxml, bach two.musicxml): 2 parts, 3 bars, 9 notes, 4 rests") != std::string::npos);
    CHECK(dn::music::scoreNames(doc) == std::vector<std::string>{"melody"});
    // No name: the file's; again: replaced.
    const fs::path mid = scratch("tune.mid");
    writeFile(mid, testMidi());
    said.clear();
    run.start("ReadMusic");
    run.typed(mid.string());
    CHECK(said.find("Read: tune (midi, tune.mid)") != std::string::npos);
    said.clear();
    run.start("ReadMusic");
    run.typed(mid.string());
    CHECK(said.find("Read again (replaced): tune") != std::string::npos);
    CHECK((dn::music::scoreNames(doc) == std::vector<std::string>{"melody", "tune"}));
    // A broken file: said, nothing kept.
    const fs::path bad = scratch("bad.mid");
    writeFile(bad, header(0, 1, 96) + chunk("MTrk", bytes({0x81, 0x81, 0x81, 0x81, 0x00})));
    said.clear();
    run.start("ReadMusic");
    run.typed(bad.string());
    CHECK(said.find("ReadMusic: bad.mid: Track 1: a bad variable-length number") != std::string::npos);
    CHECK(dn::music::scoreNames(doc).size() == 2);
    run.start("ReadMusic");
    run.typed("/nonexistent/x.mid");
    CHECK(dn::music::scoreNames(doc).size() == 2);
    // One undo step each (the same file read again changed nothing, so made no step).
    CHECK(doc.undo());
    CHECK((dn::music::scoreNames(doc) == std::vector<std::string>{"melody"}));
    CHECK(doc.undo());
    CHECK(dn::music::scoreNames(doc).empty());
}

TEST(music_64a_8_nodes)
{
    using namespace dn::nodes;
    dn::Document doc;
    const fs::path mid = scratch("nodes.mid");
    writeFile(mid, testMidi());
    Score x;
    std::string why;
    CHECK(dn::music::readMusicXml(kTestXml, x, why));
    x.name = "kept";
    dn::music::keepScore(doc, x, "ReadMusic");

    Graph g;
    const NodeId file = g.add("music.read");
    const NodeId named = g.add("music.read");
    const NodeId filt = g.add("music.events");
    const NodeId none = g.add("music.read");
    CHECK(file && named && filt && none);
    g.setValue(file, "File", Data{Value::text(mid.string())});
    g.setValue(named, "Name", Data{Value::text("kept")});
    CHECK(g.connect(named, "Events", filt, "Events"));
    g.setValue(filt, "Part", Data{Value::text("Melody")});
    g.setValue(filt, "Bar From", Data{Value::integer(2)});
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &doc;
    ev.runAll(ctx);
    auto output = [&](NodeId n, const char* port) -> const Data* {
        const NodeKind* k = g.kindOf(n);
        const NodeState* s = g.state(n);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    node %llu: %s\n", (unsigned long long)n, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? &s->outputs[size_t(o)] : nullptr;
    };
    // From the file and from the model: the same table, as attributes on the points.
    for (NodeId n : {file, named}) {
        const Data* ev0 = output(n, "Events");
        const Data* cnt = output(n, "Count");
        CHECK(ev0 && ev0->size() == 1 && cnt && cnt->size() == 1 && *(*cnt)[0].asInteger() == 13);
        if (!ev0 || ev0->empty()) continue;
        const auto* gp = (*ev0)[0].asGeometry();
        const auto attrs = gp ? attr::attributesOf(*gp) : nullptr;
        const auto* cloud = gp ? ON_PointCloud::Cast(attr::bareGeometry(*gp).get()) : nullptr;
        CHECK(attrs && cloud && cloud->m_P.Count() == 13);
        if (!attrs || !cloud) continue;
        const auto* start = attrs->find("start");
        const auto* pitch = attrs->find("pitch");
        const auto* bar = attrs->find("bar");
        const auto* rest = attrs->find("rest");
        const auto* secs = attrs->find("seconds");
        const auto* pname = attrs->find("part_name");
        CHECK(start && pitch && bar && rest && secs && pname && attrs->find("velocity") && attrs->find("voice") && attrs->find("beat") &&
              attrs->find("duration") && attrs->find("seconds_length") && attrs->find("score"));
        if (!start || !pitch || !bar || !rest || !secs || !pname) continue;
        const auto& e = expected();
        bool same = true;
        for (size_t i = 0; i < e.size(); ++i)
            same = same && near(start->num[i], e[i].start) && pitch->ints[i] == e[i].pitch && bar->ints[i] == e[i].bar &&
                   (rest->flag[i] != 0) == (e[i].pitch < 0) && near(secs->num[i], e[i].sec) && near(cloud->m_P[int(i)].x, e[i].start);
        CHECK(same);
        CHECK(pname->txt[0] == "Melody" && pname->txt[1] == "Bass");
        const Data* bars = output(n, "Bars");
        const auto* bp = bars && !bars->empty() ? (*bars)[0].asGeometry() : nullptr;
        const auto battrs = bp ? attr::attributesOf(*bp) : nullptr;
        const auto* tempo = battrs ? battrs->find("tempo") : nullptr;
        const auto* num = battrs ? battrs->find("numerator") : nullptr;
        const auto* fifths = battrs ? battrs->find("key_fifths") : nullptr;
        CHECK(tempo && num && fifths && tempo->num.size() == 3 && near(tempo->num[0], 120) && near(tempo->num[2], 60) && num->ints[2] == 3 && fifths->ints[0] == 1);
        const Data* report = output(n, "Report");
        CHECK(report && !report->empty() && report->front().asText()->find("2 parts, 3 bars, 9 notes, 4 rests") != std::string::npos);
    }
    // Music Events: the melody from bar 2 on: D5, rest, E5 (tied over), rest, F#5.
    const Data* cnt = output(filt, "Count");
    const Data* pitches = output(filt, "Pitch");
    const Data* starts = output(filt, "Start");
    CHECK(cnt && *(*cnt)[0].asInteger() == 5);
    CHECK(pitches && pitches->size() == 5 && *(*pitches)[0].asInteger() == 74 && *(*pitches)[1].asInteger() == -1 && *(*pitches)[4].asInteger() == 78);
    CHECK(starts && starts->size() == 5 && near(*(*starts)[2].asNumber(), 7));
    const Data* fev = output(filt, "Events");
    const auto* fg = fev && !fev->empty() ? (*fev)[0].asGeometry() : nullptr;
    const auto fattrs = fg ? attr::attributesOf(*fg) : nullptr;
    CHECK(fattrs && fattrs->find("bar") && fattrs->find("bar")->ints.size() == 5 && fattrs->find("bar")->ints[4] == 3 && fattrs->find("score"));
    // A pitch range (rests out), a voice, an empty part.
    g.setValue(filt, "Part", Data{Value::text("")});
    g.setValue(filt, "Bar From", Data{Value::integer(0)});
    g.setValue(filt, "Pitch Min", Data{Value::integer(70)});
    ev.runAll(ctx);
    CHECK(*(*output(filt, "Count"))[0].asInteger() == 6);
    g.setValue(filt, "Pitch Min", Data{Value::integer(-1)});
    g.setValue(filt, "Part", Data{Value::text("2")});
    g.setValue(filt, "Rests", Data{Value::boolean(false)});
    ev.runAll(ctx);
    CHECK(*(*output(filt, "Count"))[0].asInteger() == 3);
    g.setValue(filt, "Part", Data{Value::text("Drums")});
    ev.runAll(ctx);
    CHECK(*(*output(filt, "Count"))[0].asInteger() == 0 && !g.state(filt)->warnings.empty());
    // Errors said plainly: nothing given, a name not kept, a broken file.
    const NodeState* sn = g.state(none);
    CHECK(sn && sn->error.find("Give File") != std::string::npos);
    g.setValue(none, "Name", Data{Value::text("other")});
    ev.runAll(ctx);
    CHECK(g.state(none)->error.find("No score \"other\" in the model; it has: kept.") != std::string::npos);
    const fs::path bad = scratch("bad_node.mid");
    writeFile(bad, testMidi().substr(0, 40));
    g.setValue(none, "File", Data{Value::text(bad.string())});
    ev.runAll(ctx);
    CHECK(g.state(none)->error.find("cut off") != std::string::npos);
    // The kept score read again with less in it: the node by Name computes again when the model changes.
    Score fewer = x;
    fewer.events.resize(4);
    dn::music::keepScore(doc, fewer, "ReadMusic");
    g.modelChanged(doc);
    ev.runAll(ctx);
    CHECK(*(*output(named, "Count"))[0].asInteger() == 4);
    // Rests off: notes only.
    g.setValue(file, "Rests", Data{Value::boolean(false)});
    ev.runAll(ctx);
    CHECK(*(*output(file, "Count"))[0].asInteger() == 9);
}

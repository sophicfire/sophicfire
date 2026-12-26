// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): scores read into one event list, kept in the document as
// data (not geometry), for the music nodes (core/nodes/KindsMusic.cpp), ReadMusic and MCP's read_music. No Qt here.
//
// Readers, each written from its public description (no outside music library, no other parser code):
// - Standard MIDI File 1.0 (.mid): formats 0 and 1; tempo, time and key signature meta events; note on / off (a note-on of
//   velocity 0 is an off); several tracks; running status; variable-length quantities; PPQ ticks to beats and seconds.
// - MusicXML partwise (.musicxml, .xml) through our own small XML reader below, and compressed .mxl (a zip: its
//   META-INF/container.xml names the score; stored or deflated with the zlib openNURBS carries).
//
// One event list from both. Beats are quarter notes from the start of the score (a MIDI file's PPQ ticks / PPQ; a MusicXML
// duration / divisions). Every note is one event (a tied note is one event as long as its tied parts); every silence of a
// voice is a rest event (MusicXML: its rests, consecutive ones in a bar joined; MIDI: the gaps of a part inside each bar).
// Parts: a MusicXML part; a format-1 MIDI file's tracks that have notes; a format-0 file's channels. Voices: MusicXML's
// <voice>; a MIDI part's channels in the order they first play (1 for most files).

#include <cstdint>
#include <string>
#include <vector>

namespace dn {
class Document;
}

namespace dn::music {

struct Event {
    double start = 0;        // beats (quarter notes) from the start of the score
    double duration = 0;     // beats
    int pitch = -1;          // MIDI note number (60 = middle C); -1 for a rest
    int velocity = 0;        // 1..127 (a rest: 0)
    int part = 1;            // 1-based, Score::parts[part - 1]
    int voice = 1;           // 1-based (MusicXML's <voice> number as written)
    int bar = 1;             // 1-based index into Score::bars
    double beat = 0;         // beats from the start of its bar (0: on the bar line)
    double seconds = 0;      // start in seconds (tempo map)
    double secondsLength = 0;  // duration in seconds
    bool rest() const { return pitch < 0; }
};

struct Bar {
    int number = 1;          // 1-based, in order
    std::string label;       // MusicXML's measure number as written ("0" for a pickup, "12a"); MIDI: the number
    double start = 0;        // beats
    double length = 4;       // beats
    int numerator = 4, denominator = 4;  // the time signature in force
};

struct TimeChange {
    double start = 0;
    int bar = 1;
    int numerator = 4, denominator = 4;
};
struct KeyChange {
    double start = 0;
    int bar = 1;
    int fifths = 0;          // -7 (seven flats) .. 7 (seven sharps)
    bool minor = false;
};
struct TempoChange {
    double start = 0;
    int bar = 1;
    double bpm = 120;        // quarter notes a minute
    double seconds = 0;      // when it starts
};

struct Part {
    std::string id;          // MusicXML's part id; MIDI: "T1" (track 1) or "C1" (channel 1)
    std::string name;
};

struct Score {
    std::string name;        // what the document calls it
    std::string source;      // the file's name it was read from
    std::string format;      // "midi" or "musicxml"
    int midiFormat = -1;     // 0 or 1 for a MIDI file
    int ticksPerQuarter = 0; // a MIDI file's PPQ
    std::vector<Part> parts;
    std::vector<Event> events;  // sorted by start, part, voice, pitch (a rest before notes)
    std::vector<Bar> bars;
    std::vector<TimeChange> times;
    std::vector<KeyChange> keys;
    std::vector<TempoChange> tempos;
    double length = 0;       // beats: the end of the last bar
    double lengthSeconds = 0;
    std::vector<std::string> notes;  // what was read in a simplified way or left out (grace notes, SMPTE timing ...)

    int noteCount() const;
    int restCount() const;
};

// ---- reading
// From a file's bytes; the format from the bytes themselves (MThd, a zip, XML text), `fileName` only names it. False with
// `why` (one clear sentence: where and what) for a file that cannot be read; never throws or crashes on broken input.
// 2026-12-23: MusicXML's repeats (|: :|, numbered endings) are played out by default, so time runs as the piece is heard
// (a note in Score::notes says so; each bar's label keeps its written number); expandRepeats false keeps the written
// measures. Dynamic marks (p, mf, ff) and hairpins become velocities.
struct ReadOptions {
    bool expandRepeats = true;
};
bool readMidi(const std::string& bytes, Score& out, std::string& why);
bool readMusicXml(const std::string& text, Score& out, std::string& why, const ReadOptions& options = {});
bool readMxl(const std::string& bytes, Score& out, std::string& why, const ReadOptions& options = {});
bool readMusic(const std::string& bytes, const std::string& fileName, Score& out, std::string& why, const ReadOptions& options = {});
bool readMusicFile(const std::string& pathUtf8, Score& out, std::string& why, const ReadOptions& options = {});

// ---- text
// "C major", "F# minor", "Bb major" ...
std::string keyName(int fifths, bool minor);
// One line: parts, bars, notes, rests, time signatures, keys, tempi, length.
std::string summary(const Score& s);
std::string toJson(const Score& s);
bool fromJson(const std::string& text, Score& out, std::string& why);

// ---- filtering (music.events, read_music op=events)
struct Filter {
    int part = 0;            // 0: every part
    std::string partName;    // set: the part with this id or name
    int voice = 0;           // 0: every voice
    int barFrom = 0, barTo = 0;      // 0: open
    int pitchMin = -1, pitchMax = -1;  // -1: open (a pitch range leaves rests out)
    bool rests = true;
};
std::vector<int> filtered(const Score& s, const Filter& f);  // indices into s.events

// ---- the document (text DNURBS.Music, undoable, saved in the 3dm as our own document data)
constexpr const char* kDocumentKey = "DNURBS.Music";
std::vector<std::string> scoreNames(const Document& doc);
bool findScore(const Document& doc, const std::string& name, Score& out);
// Adds the score (or replaces the one of its name) as one undo step named `step` (part of the open one when one is open).
void keepScore(Document& doc, const Score& s, const std::string& step);
bool removeScore(Document& doc, const std::string& name, const std::string& step);
// A name from a file's name ("bwv846" from ".../bwv846.musicxml"; spaces, quotes and = made _).
std::string nameFromFile(const std::string& path);

}  // namespace dn::music

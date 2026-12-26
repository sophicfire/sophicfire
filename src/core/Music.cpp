// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A: scores read into one event list (core/Music.h). Written from the public descriptions of the Standard MIDI File
// 1.0, MusicXML (partwise) and the zip file format; no music library and no other parser code.
#include "core/Music.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <tuple>

#include "core/Document.h"
#include "core/NamedItems.h"  // document text
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "opennurbs_zlib.h"  // the zlib openNURBS carries (z_ prefixed): .mxl entries

namespace dn::music {

namespace {

constexpr double kEps = 1e-7;
constexpr size_t kMaxFile = size_t(64) << 20;    // 64 MB: no score is that big
constexpr size_t kMaxEvents = 2000000;
constexpr size_t kMaxBars = 200000;

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// ---- what both readers give, before bars, seconds and rests are worked out -------------------------------------------

struct RawNote {
    double start = 0, dur = 0;
    int pitch = -1, vel = 0, part = 1, voice = 1;
    int measure = -1;  // MusicXML: the measure it was written in (rests are joined inside one)
    bool rest() const { return pitch < 0; }
};

struct Raw {
    std::vector<RawNote> notes;
    std::vector<Bar> bars;  // MusicXML: its measures; MIDI: none (made from the time signatures)
    std::vector<TimeChange> times;
    std::vector<KeyChange> keys;
    std::vector<TempoChange> tempos;
    double end = 0;          // MIDI: the last tick in beats
    bool fillRests = false;  // MIDI: the silences of each part's voices become rests
};

int barIndexAt(const std::vector<Bar>& bars, double t)
{
    // The last bar starting at or before t (0-based).
    auto it = std::upper_bound(bars.begin(), bars.end(), t + kEps, [](double v, const Bar& b) { return v < b.start; });
    if (it == bars.begin()) return 0;
    return int(it - bars.begin()) - 1;
}

double secondsAt(const std::vector<TempoChange>& tempos, double beat)
{
    // tempos sorted, the first at 0, each with its own `seconds` worked out.
    const TempoChange* t = &tempos.front();
    for (const TempoChange& c : tempos)
        if (c.start <= beat + kEps) t = &c;
    return t->seconds + (beat - t->start) * 60.0 / t->bpm;
}

bool finish(Raw& raw, Score& s, std::string& why)
{
    // Time signatures: sorted, one per moment (the last given wins), 4/4 from the start when none is there.
    std::stable_sort(raw.times.begin(), raw.times.end(), [](const TimeChange& a, const TimeChange& b) { return a.start < b.start; });
    std::vector<TimeChange> times;
    for (const TimeChange& t : raw.times) {
        if (!times.empty() && std::abs(times.back().start - t.start) < kEps) times.back() = t;
        else if (times.empty() || times.back().numerator != t.numerator || times.back().denominator != t.denominator) times.push_back(t);
    }
    if (times.empty() || times.front().start > kEps) {
        times.insert(times.begin(), TimeChange{0, 1, 4, 4});
        if (raw.bars.empty()) s.notes.push_back("no time signature at the start: 4/4 assumed");
    }
    // Bars: MusicXML's measures; for MIDI made from the time signatures, up to the end of the bar the last tick is in.
    if (raw.bars.empty()) {
        double end = raw.end;
        for (const RawNote& n : raw.notes) end = std::max(end, n.start + n.dur);
        double t = 0;
        size_t ti = 0;
        do {
            while (ti + 1 < times.size() && times[ti + 1].start <= t + kEps) ++ti;
            Bar b;
            b.number = int(raw.bars.size()) + 1;
            b.label = std::to_string(b.number);
            b.start = t;
            b.numerator = times[ti].numerator;
            b.denominator = times[ti].denominator;
            b.length = 4.0 * b.numerator / b.denominator;
            if (ti + 1 < times.size() && t + b.length > times[ti + 1].start + kEps) {
                b.length = times[ti + 1].start - t;  // a time signature in the middle of a bar: the bar ends there
                s.notes.push_back(fmt("a time signature in the middle of bar %d: the bar ends there (%s beats)", b.number, num(b.length).c_str()));
            }
            raw.bars.push_back(b);
            t += b.length;
            if (raw.bars.size() > kMaxBars) return why = fmt("more than %zu bars: not read.", kMaxBars), false;
        } while (t < end - kEps);
    }
    s.bars = raw.bars;
    for (size_t i = 0; i < s.bars.size(); ++i) s.bars[i].number = int(i) + 1;
    s.length = s.bars.back().start + s.bars.back().length;
    for (TimeChange& t : times) t.bar = barIndexAt(s.bars, t.start) + 1;
    s.times = times;
    // Keys: sorted, one per moment; none given: none listed (C major assumed by whoever reads it).
    std::stable_sort(raw.keys.begin(), raw.keys.end(), [](const KeyChange& a, const KeyChange& b) { return a.start < b.start; });
    for (const KeyChange& k : raw.keys) {
        if (!s.keys.empty() && std::abs(s.keys.back().start - k.start) < kEps) s.keys.back() = k;
        else if (s.keys.empty() || s.keys.back().fifths != k.fifths || s.keys.back().minor != k.minor) s.keys.push_back(k);
    }
    for (KeyChange& k : s.keys) k.bar = barIndexAt(s.bars, k.start) + 1;
    // Tempi: sorted, one per moment, 120 from the start when none is there; each one's start in seconds.
    std::stable_sort(raw.tempos.begin(), raw.tempos.end(), [](const TempoChange& a, const TempoChange& b) { return a.start < b.start; });
    for (const TempoChange& t : raw.tempos) {
        if (!(t.bpm > 0) || !std::isfinite(t.bpm)) continue;
        if (!s.tempos.empty() && std::abs(s.tempos.back().start - t.start) < kEps) s.tempos.back() = t;
        else if (s.tempos.empty() || std::abs(s.tempos.back().bpm - t.bpm) > 1e-9) s.tempos.push_back(t);
    }
    if (s.tempos.empty() || s.tempos.front().start > kEps) s.tempos.insert(s.tempos.begin(), TempoChange{0, 1, 120, 0});
    for (size_t i = 0; i < s.tempos.size(); ++i) {
        TempoChange& t = s.tempos[i];
        t.bar = barIndexAt(s.bars, t.start) + 1;
        t.seconds = i == 0 ? 0 : s.tempos[i - 1].seconds + (t.start - s.tempos[i - 1].start) * 60.0 / s.tempos[i - 1].bpm;
    }

    std::vector<RawNote> notes;
    notes.reserve(raw.notes.size());
    for (const RawNote& n : raw.notes)
        if (!n.rest()) notes.push_back(n);
    if (raw.fillRests) {
        // Every voice of every part: the silences inside each bar, one rest each.
        std::set<std::pair<int, int>> voices;
        for (const RawNote& n : notes) voices.insert({n.part, n.voice});
        for (const auto& [part, voice] : voices) {
            std::vector<std::pair<double, double>> sounding;
            for (const RawNote& n : notes)
                if (n.part == part && n.voice == voice) sounding.push_back({n.start, n.start + n.dur});
            std::sort(sounding.begin(), sounding.end());
            std::vector<std::pair<double, double>> merged;
            for (const auto& iv : sounding) {
                if (!merged.empty() && iv.first <= merged.back().second + kEps) merged.back().second = std::max(merged.back().second, iv.second);
                else merged.push_back(iv);
            }
            size_t k = 0;
            for (const Bar& b : s.bars) {
                double t = b.start;
                const double e = b.start + b.length;
                while (k < merged.size() && merged[k].second <= b.start + kEps) ++k;
                for (size_t j = k; j < merged.size() && merged[j].first < e - kEps; ++j) {
                    if (merged[j].first > t + kEps) notes.push_back(RawNote{t, merged[j].first - t, -1, 0, part, voice, -1});
                    t = std::max(t, merged[j].second);
                }
                if (t < e - kEps) notes.push_back(RawNote{t, e - t, -1, 0, part, voice, -1});
            }
        }
    } else {
        // MusicXML's rests, consecutive ones of a voice in one measure joined.
        std::vector<RawNote> rests;
        for (const RawNote& n : raw.notes)
            if (n.rest() && n.dur > kEps) rests.push_back(n);
        std::stable_sort(rests.begin(), rests.end(), [](const RawNote& a, const RawNote& b) {
            return std::tie(a.part, a.voice, a.start) < std::tie(b.part, b.voice, b.start);
        });
        for (size_t i = 0; i < rests.size(); ++i) {
            RawNote r = rests[i];
            while (i + 1 < rests.size() && rests[i + 1].part == r.part && rests[i + 1].voice == r.voice && rests[i + 1].measure == r.measure &&
                   std::abs(rests[i + 1].start - (r.start + r.dur)) < kEps)
                r.dur += rests[++i].dur;
            notes.push_back(r);
        }
    }
    if (notes.size() > kMaxEvents) return why = fmt("more than %zu notes and rests: not read.", kMaxEvents), false;
    s.events.clear();
    s.events.reserve(notes.size());
    for (const RawNote& n : notes) {
        Event e;
        e.start = n.start;
        e.duration = n.dur;
        e.pitch = n.pitch;
        e.velocity = n.rest() ? 0 : n.vel;
        e.part = n.part;
        e.voice = n.voice;
        const int bi = barIndexAt(s.bars, n.start);
        e.bar = bi + 1;
        e.beat = n.start - s.bars[size_t(bi)].start;
        if (std::abs(e.beat) < 1e-9) e.beat = 0;
        e.seconds = secondsAt(s.tempos, n.start);
        e.secondsLength = secondsAt(s.tempos, n.start + n.dur) - e.seconds;
        s.events.push_back(e);
    }
    std::stable_sort(s.events.begin(), s.events.end(), [](const Event& a, const Event& b) {
        if (std::abs(a.start - b.start) > kEps) return a.start < b.start;
        return std::tie(a.part, a.voice, a.pitch) < std::tie(b.part, b.voice, b.pitch);
    });
    s.lengthSeconds = secondsAt(s.tempos, s.length);
    return true;
}

// ---- Standard MIDI File ----------------------------------------------------------------------------------------------

unsigned be16(const unsigned char* p) { return unsigned(p[0]) << 8 | p[1]; }
unsigned be32(const unsigned char* p) { return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3]; }

struct MidiNote {
    std::uint64_t on = 0, off = 0;
    int channel = 0, pitch = 0, vel = 0, track = 0;
};

}  // namespace

bool readMidi(const std::string& bytes, Score& out, std::string& why)
{
    out = Score{};
    out.format = "midi";
    const auto* d = reinterpret_cast<const unsigned char*>(bytes.data());
    const size_t size = bytes.size();
    if (size < 8 || std::memcmp(d, "MThd", 4) != 0) return why = "Not a MIDI file: it does not start with an MThd header.", false;
    const unsigned hlen = be32(d + 4);
    if (hlen < 6) return why = fmt("The MIDI header chunk says %u bytes; it needs at least 6.", hlen), false;
    if (size < 8 + size_t(hlen)) return why = fmt("The MIDI header chunk is cut off: it says %u bytes, the file has %zu after it.", hlen, size - 8), false;
    const unsigned format = be16(d + 8), ntrks = be16(d + 10), division = be16(d + 12);
    if (format == 2) return why = "MIDI format 2 (independent sequences) is not read; formats 0 and 1 are.", false;
    if (format > 2) return why = fmt("MIDI format %u is not a format the Standard MIDI File knows (0, 1 or 2).", format), false;
    if (division & 0x8000) return why = "This MIDI file counts time in SMPTE frames, which is not read; only ticks per quarter note are.", false;
    if (division == 0) return why = "The MIDI header gives 0 ticks per quarter note.", false;
    out.midiFormat = int(format);
    out.ticksPerQuarter = int(division);
    const double ppq = division;

    std::vector<MidiNote> notes;
    struct TickTempo { std::uint64_t tick; double bpm; };
    struct TickTime { std::uint64_t tick; int nn, den; };
    struct TickKey { std::uint64_t tick; int sf; bool minor; };
    std::vector<TickTempo> tempos;
    std::vector<TickTime> times;
    std::vector<TickKey> keys;
    std::vector<std::string> trackNames;
    std::uint64_t lastTick = 0;
    int unmatchedOffs = 0, zeroLength = 0, leftOpen = 0;

    size_t pos = 8 + hlen;
    int track = 0;
    while (pos < size) {
        if (size - pos < 8) {
            if (track >= int(ntrks)) {
                out.notes.push_back(fmt("%zu bytes after the last track left out", size - pos));
                break;
            }
            return why = fmt("The file is cut off after track %d: %zu bytes where a chunk header (8 bytes) should be.", track, size - pos), false;
        }
        const std::string type(reinterpret_cast<const char*>(d + pos), 4);
        const unsigned len = be32(d + pos + 4);
        const size_t body = pos + 8;
        if (type != "MTrk") {
            if (size - body < len) {
                if (track >= int(ntrks)) {
                    out.notes.push_back("a cut-off chunk after the last track left out");
                    break;
                }
                return why = fmt("A chunk at byte %zu is cut off: it says %u bytes, the file has %zu after its header.", pos, len, size - body), false;
            }
            out.notes.push_back("a chunk \"" + std::string(type.begin(), type.end()) + "\" left out (not a track)");
            pos = body + len;
            continue;
        }
        ++track;
        if (size - body < len)
            return why = fmt("Track %d is cut off: its chunk says %u bytes, the file has %zu after its header.", track, len, size - body), false;
        const unsigned char* t = d + body;
        size_t i = 0;
        std::uint64_t tick = 0;
        unsigned running = 0;
        bool ended = false;
        std::map<std::pair<int, int>, std::vector<std::pair<std::uint64_t, int>>> open;  // (channel, pitch) -> (tick, velocity)
        auto vlq = [&](std::uint32_t& v, const char* what) {
            v = 0;
            const size_t at = i;
            for (int k = 0; k < 4; ++k) {
                if (i >= len) {
                    why = fmt("Track %d: the %s at byte %zu is cut off (a variable-length number runs past the end of the track).", track, what, body + at);
                    return false;
                }
                const unsigned char c = t[i++];
                v = (v << 7) | (c & 0x7F);
                if (!(c & 0x80)) return true;
            }
            why = fmt("Track %d: a bad variable-length number (%s) at byte %zu: more than 4 bytes.", track, what, body + at);
            return false;
        };
        while (i < len) {
            std::uint32_t delta = 0;
            if (!vlq(delta, "time delta")) return false;
            tick += delta;
            if (i >= len) return why = fmt("Track %d is cut off after a time delta at byte %zu.", track, body + i), false;
            const size_t at = i;
            unsigned status = t[i];
            if (status == 0xFF) {
                ++i;
                if (i >= len) return why = fmt("Track %d: a meta event at byte %zu is cut off.", track, body + at), false;
                const unsigned mt = t[i++];
                std::uint32_t mlen = 0;
                if (!vlq(mlen, "meta event's length")) return false;
                if (mlen > len - i) return why = fmt("Track %d: a meta event at byte %zu says %u bytes, the track has %zu left.", track, body + at, mlen, len - i), false;
                const unsigned char* m = t + i;
                if (mt == 0x2F) {
                    ended = true;
                    i += mlen;
                    break;
                }
                if (mt == 0x51) {
                    if (mlen == 3) {
                        const unsigned us = unsigned(m[0]) << 16 | unsigned(m[1]) << 8 | m[2];
                        if (us > 0) tempos.push_back({tick, 60000000.0 / us});
                        else out.notes.push_back(fmt("track %d: a tempo of 0 microseconds left out", track));
                    } else out.notes.push_back(fmt("track %d: a tempo event of %u bytes (not 3) left out", track, mlen));
                } else if (mt == 0x58) {
                    if (mlen >= 2 && m[0] > 0 && m[1] <= 6) times.push_back({tick, m[0], 1 << m[1]});
                    else out.notes.push_back(fmt("track %d: a time signature that cannot be (byte %zu) left out", track, body + at));
                } else if (mt == 0x59) {
                    if (mlen >= 2 && std::int8_t(m[0]) >= -7 && std::int8_t(m[0]) <= 7) keys.push_back({tick, std::int8_t(m[0]), m[1] == 1});
                    else out.notes.push_back(fmt("track %d: a key signature that cannot be (byte %zu) left out", track, body + at));
                } else if (mt == 0x03) {
                    if (int(trackNames.size()) < track) trackNames.resize(size_t(track));
                    trackNames[size_t(track) - 1] = std::string(reinterpret_cast<const char*>(m), mlen);
                }
                i += mlen;
                running = 0;  // meta events cancel running status
                continue;
            }
            if (status == 0xF0 || status == 0xF7) {
                ++i;
                std::uint32_t slen = 0;
                if (!vlq(slen, "system exclusive length")) return false;
                if (slen > len - i) return why = fmt("Track %d: a system exclusive message at byte %zu says %u bytes, the track has %zu left.", track, body + at, slen, len - i), false;
                i += slen;
                running = 0;
                continue;
            }
            if (status & 0x80) {
                if (status >= 0xF0) return why = fmt("Track %d: the byte %02X at byte %zu is a system message, which a MIDI file cannot hold.", track, status, body + at), false;
                running = status;
                ++i;
            } else {
                if (!running) return why = fmt("Track %d: a data byte at byte %zu with no status before it (running status with nothing to run on).", track, body + at), false;
                status = running;
            }
            const unsigned kind = status & 0xF0;
            const int channel = int(status & 0x0F);
            const size_t n = (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
            if (len - i < n) return why = fmt("Track %d is cut off in the middle of a message at byte %zu.", track, body + at), false;
            for (size_t k = 0; k < n; ++k)
                if (t[i + k] & 0x80) return why = fmt("Track %d: a message at byte %zu has a data byte of %02X (data bytes are below 80).", track, body + at, t[i + k]), false;
            const int a = t[i], b = n > 1 ? t[i + 1] : 0;
            i += n;
            if (kind == 0x90 && b > 0) {
                open[{channel, a}].push_back({tick, b});
            } else if (kind == 0x80 || kind == 0x90) {
                auto it = open.find({channel, a});
                if (it == open.end() || it->second.empty()) {
                    ++unmatchedOffs;
                    continue;
                }
                const auto [on, vel] = it->second.front();
                it->second.erase(it->second.begin());
                if (tick == on) {
                    ++zeroLength;
                    continue;
                }
                notes.push_back({on, tick, channel, a, vel, track});
            }
        }
        if (!ended) out.notes.push_back(fmt("track %d has no End of Track event", track));
        else if (i < len) out.notes.push_back(fmt("track %d: %zu bytes after its End of Track left out", track, len - i));
        lastTick = std::max(lastTick, tick);
        for (auto& [key, list] : open)
            for (const auto& [on, vel] : list) {
                ++leftOpen;
                if (tick > on) notes.push_back({on, tick, key.first, key.second, vel, track});
            }
        pos = body + len;
    }
    if (track == 0) return why = "The MIDI file has no tracks (no MTrk chunk).", false;
    if (track != int(ntrks)) out.notes.push_back(fmt("the header says %u tracks; %d were read", ntrks, track));
    if (unmatchedOffs) out.notes.push_back(fmt("%d note-offs with no note-on left out", unmatchedOffs));
    if (zeroLength) out.notes.push_back(fmt("%d notes of no length left out", zeroLength));
    if (leftOpen) out.notes.push_back(fmt("%d notes never switched off: ended at the end of their track", leftOpen));

    // Parts: format 1, the tracks with notes (voices: their channels in the order they first play); format 0, the channels.
    std::stable_sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.on < b.on; });
    std::map<int, int> partOf;                       // track or channel -> part
    std::map<std::pair<int, int>, int> voiceOf;      // (part, channel) -> voice
    std::map<int, int> voicesIn;
    Raw raw;
    raw.fillRests = true;
    for (const MidiNote& n : notes) {
        const int key = format == 0 ? n.channel : n.track;
        auto pit = partOf.find(key);
        if (pit == partOf.end()) {
            pit = partOf.emplace(key, int(partOf.size()) + 1).first;
            Part p;
            if (format == 0) {
                p.id = "C" + std::to_string(n.channel + 1);
                p.name = "Channel " + std::to_string(n.channel + 1);
            } else {
                p.id = "T" + std::to_string(n.track);
                p.name = size_t(n.track) <= trackNames.size() && !trackNames[size_t(n.track) - 1].empty() ? trackNames[size_t(n.track) - 1]
                                                                                                         : "Track " + std::to_string(n.track);
            }
            out.parts.push_back(p);
        }
        const int part = pit->second;
        auto vit = voiceOf.find({part, n.channel});
        if (vit == voiceOf.end()) vit = voiceOf.emplace(std::make_pair(part, n.channel), ++voicesIn[part]).first;
        raw.notes.push_back(RawNote{double(n.on) / ppq, double(n.off - n.on) / ppq, n.pitch, n.vel, part, vit->second, -1});
    }
    for (const TickTempo& t : tempos) raw.tempos.push_back(TempoChange{double(t.tick) / ppq, 1, t.bpm, 0});
    for (const TickTime& t : times) raw.times.push_back(TimeChange{double(t.tick) / ppq, 1, t.nn, t.den});
    for (const TickKey& k : keys) raw.keys.push_back(KeyChange{double(k.tick) / ppq, 1, k.sf, k.minor});
    raw.end = double(lastTick) / ppq;
    return finish(raw, out, why);
}

// ---- a small XML reader (enough for MusicXML: elements, attributes, text, entities, comments, CDATA, a DOCTYPE) --------

namespace {

struct XNode {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XNode> kids;
    std::string text;
    size_t at = 0;  // where it starts in the text (for a line number)

    const XNode* child(const char* n) const
    {
        for (const XNode& k : kids)
            if (k.name == n) return &k;
        return nullptr;
    }
    std::string attr(const char* n) const
    {
        for (const auto& [k, v] : attrs)
            if (k == n) return v;
        return {};
    }
    std::string childText(const char* n) const
    {
        const XNode* c = child(n);
        if (!c) return {};
        std::string t = c->text;
        const size_t a = t.find_first_not_of(" \t\r\n"), b = t.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    }
};

int lineAt(const std::string& s, size_t pos)
{
    return 1 + int(std::count(s.begin(), s.begin() + std::ptrdiff_t(std::min(pos, s.size())), '\n'));
}

void appendUtf8(std::string& out, unsigned long c)
{
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | (c >> 6)), out += char(0x80 | (c & 0x3F));
    else if (c < 0x10000) out += char(0xE0 | (c >> 12)), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
    else if (c < 0x110000)
        out += char(0xF0 | (c >> 18)), out += char(0x80 | ((c >> 12) & 0x3F)), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
}

std::string decodeEntities(const std::string& s)
{
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 12) {
            out += s[i];
            continue;
        }
        const std::string e = s.substr(i + 1, semi - i - 1);
        if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "amp") out += '&';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (e.size() > 1 && e[0] == '#') {
            char* endp = nullptr;
            const unsigned long c = (e[1] == 'x' || e[1] == 'X') ? std::strtoul(e.c_str() + 2, &endp, 16) : std::strtoul(e.c_str() + 1, &endp, 10);
            if (endp && *endp == 0) appendUtf8(out, c);
        } else {
            out += s.substr(i, semi - i + 1);  // an entity a DTD would define: kept as written
        }
        i = semi;
    }
    return out;
}

bool isNameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ':' || c == '.' || (static_cast<unsigned char>(c) >= 0x80); }

bool parseXml(const std::string& s, XNode& root, std::string& why)
{
    std::vector<XNode*> stack;
    XNode doc;
    stack.push_back(&doc);
    size_t i = 0;
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) i = 3;
    auto fail = [&](size_t at, const std::string& what) {
        why = fmt("The XML is broken at line %d: %s.", lineAt(s, at), what.c_str());
        return false;
    };
    while (i < s.size()) {
        if (s[i] != '<') {
            const size_t e = s.find('<', i);
            const std::string text = s.substr(i, (e == std::string::npos ? s.size() : e) - i);
            if (stack.size() > 1) stack.back()->text += decodeEntities(text);
            else if (text.find_first_not_of(" \t\r\n") != std::string::npos) return fail(i, "text outside the root element");
            i = e == std::string::npos ? s.size() : e;
            continue;
        }
        if (s.compare(i, 4, "<!--") == 0) {
            const size_t e = s.find("-->", i + 4);
            if (e == std::string::npos) return fail(i, "a comment is never closed");
            i = e + 3;
        } else if (s.compare(i, 9, "<![CDATA[") == 0) {
            const size_t e = s.find("]]>", i + 9);
            if (e == std::string::npos) return fail(i, "a CDATA section is never closed");
            if (stack.size() > 1) stack.back()->text += s.substr(i + 9, e - i - 9);
            i = e + 3;
        } else if (s.compare(i, 2, "<?") == 0) {
            const size_t e = s.find("?>", i + 2);
            if (e == std::string::npos) return fail(i, "a processing instruction is never closed");
            i = e + 2;
        } else if (s.compare(i, 2, "<!") == 0) {
            // <!DOCTYPE ... [ ... ]>: skipped, quotes and the internal subset minded.
            int depth = 0;
            char quote = 0;
            size_t j = i + 2;
            for (; j < s.size(); ++j) {
                const char c = s[j];
                if (quote) {
                    if (c == quote) quote = 0;
                } else if (c == '"' || c == '\'') quote = c;
                else if (c == '[') ++depth;
                else if (c == ']') --depth;
                else if (c == '>' && depth <= 0) break;
            }
            if (j >= s.size()) return fail(i, "a declaration (<!...>) is never closed");
            i = j + 1;
        } else if (s.compare(i, 2, "</") == 0) {
            size_t j = i + 2;
            while (j < s.size() && isNameChar(s[j])) ++j;
            const std::string name = s.substr(i + 2, j - i - 2);
            while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
            if (j >= s.size() || s[j] != '>') return fail(i, "an end tag </" + name + " is not closed with >");
            if (stack.size() < 2) return fail(i, "</" + name + "> closes nothing");
            if (stack.back()->name != name) return fail(i, "</" + name + "> closes <" + stack.back()->name + ">");
            stack.pop_back();
            i = j + 1;
        } else {
            size_t j = i + 1;
            while (j < s.size() && isNameChar(s[j])) ++j;
            if (j == i + 1) return fail(i, "a < that starts no tag");
            if (stack.size() > 2000) return fail(i, "elements nested more than 2000 deep");
            XNode node;
            node.name = s.substr(i + 1, j - i - 1);
            node.at = i;
            bool selfClosed = false;
            for (;;) {
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (j >= s.size()) return fail(i, "the tag <" + node.name + " is never closed");
                if (s[j] == '>') {
                    ++j;
                    break;
                }
                if (s[j] == '/') {
                    if (j + 1 >= s.size() || s[j + 1] != '>') return fail(j, "a / in the tag <" + node.name + " not followed by >");
                    selfClosed = true;
                    j += 2;
                    break;
                }
                const size_t a = j;
                while (j < s.size() && isNameChar(s[j])) ++j;
                if (j == a) return fail(j, "something that is not an attribute in the tag <" + node.name + ">");
                const std::string an = s.substr(a, j - a);
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (j >= s.size() || s[j] != '=') return fail(j, "the attribute " + an + " of <" + node.name + "> has no value");
                ++j;
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (j >= s.size() || (s[j] != '"' && s[j] != '\'')) return fail(j, "the attribute " + an + " of <" + node.name + "> is not in quotes");
                const char q = s[j];
                const size_t e = s.find(q, j + 1);
                if (e == std::string::npos) return fail(j, "the attribute " + an + " of <" + node.name + "> is never closed");
                node.attrs.push_back({an, decodeEntities(s.substr(j + 1, e - j - 1))});
                j = e + 1;
            }
            if (stack.size() == 1 && !doc.kids.empty()) return fail(i, "a second root element <" + node.name + ">");
            stack.back()->kids.push_back(std::move(node));
            if (!selfClosed) stack.push_back(&stack.back()->kids.back());
            i = j;
        }
    }
    if (stack.size() > 1) return fail(s.size(), "<" + stack.back()->name + "> is never closed (the file ends inside it)");
    if (doc.kids.empty()) return why = "The XML has no root element.", false;
    root = std::move(doc.kids.front());
    return true;
}

double toNumber(const std::string& t, bool& ok)
{
    ok = false;
    if (t.empty()) return 0;
    char* e = nullptr;
    const double v = std::strtod(t.c_str(), &e);
    while (e && *e && std::isspace(static_cast<unsigned char>(*e))) ++e;
    ok = e && *e == 0 && std::isfinite(v);
    return v;
}

}  // namespace

// 2026-12-23: a dynamic mark (<dynamics><p/>) as a MIDI velocity, the usual scale: pp 33, p 49, mp 64, mf 80, f 96,
// ff 112. 0: not a level (sf, sfz and the like accent one note and leave the level as it was).
int dynamicVelocity(const std::string& mark)
{
    static const std::pair<const char*, int> kMarks[] = {{"pppppp", 4}, {"ppppp", 6}, {"pppp", 10}, {"ppp", 16}, {"pp", 33},  {"p", 49},    {"mp", 64},
                                                         {"mf", 80},    {"f", 96},    {"ff", 112},  {"fff", 126}, {"ffff", 127}, {"fffff", 127}, {"ffffff", 127},
                                                         {"fp", 49},    {"sfp", 49},  {"sfpp", 33}};
    for (const auto& [name, v] : kMarks)
        if (mark == name) return v;
    return 0;
}

// 2026-12-23: what the first part's barlines say about repeats, one per measure.
struct MeasureMark {
    bool forward = false, backward = false;
    int times = 2;            // a backward repeat: how many times its stretch is played
    std::vector<int> ending;  // the times through it belongs to (a first or second ending); empty: every time
};

// The measures in the order they are played: repeats (|: :|, a :| alone goes back to the last repeat's end or the
// start) and their numbered endings. D.C. and D.S. jumps are not followed.
std::vector<int> playOrder(const std::vector<MeasureMark>& m)
{
    std::vector<int> order;
    const int n = int(m.size());
    int start = 0, pass = 1;
    bool endingsDone = false;  // the repeat is over once its endings are behind
    for (int i = 0; i < n && order.size() <= kMaxBars;) {
        const MeasureMark& x = m[size_t(i)];
        if ((x.forward && i != start) || (endingsDone && x.ending.empty())) start = i, pass = 1, endingsDone = false;
        const bool inEnding = !x.ending.empty();
        if (inEnding && std::find(x.ending.begin(), x.ending.end(), pass) == x.ending.end()) {
            if (x.backward && pass >= x.times) endingsDone = true;  // another time's ending, its jump back used up
            ++i;
            continue;
        }
        order.push_back(i);
        if (x.backward && pass < x.times) {
            ++pass;
            i = start;
            continue;
        }
        if (x.backward && !inEnding) start = i + 1, pass = 1;
        else if (inEnding && (x.backward || pass > 1)) endingsDone = true;
        ++i;
    }
    return order;
}

// The score as played: each measure of `order` in turn, with its notes and its tempo, key and time changes.
void playOut(Raw& raw, const std::vector<int>& order)
{
    const size_t n = raw.bars.size();
    std::vector<Bar> bars;
    std::vector<double> at(order.size(), 0);
    double t = 0;
    for (size_t k = 0; k < order.size(); ++k) {
        Bar b = raw.bars[size_t(order[k])];
        at[k] = t;
        b.start = t;
        t += b.length;
        bars.push_back(b);
    }
    std::vector<std::vector<size_t>> inMeasure(n);
    for (size_t i = 0; i < raw.notes.size(); ++i)
        if (raw.notes[i].measure >= 0 && size_t(raw.notes[i].measure) < n) inMeasure[size_t(raw.notes[i].measure)].push_back(i);
    std::vector<RawNote> notes;
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t m = size_t(order[k]);
        for (size_t i : inMeasure[m]) {
            RawNote r = raw.notes[i];
            r.start += at[k] - raw.bars[m].start;
            r.measure = int(k);
            notes.push_back(r);
        }
    }
    auto moved = [&](auto& changes) {
        auto old = changes;
        changes.clear();
        for (size_t k = 0; k < order.size(); ++k) {
            const size_t m = size_t(order[k]);
            for (const auto& c : old)
                if (size_t(barIndexAt(raw.bars, c.start)) == m) {
                    auto x = c;
                    x.start += at[k] - raw.bars[m].start;
                    changes.push_back(x);
                }
        }
    };
    moved(raw.times), moved(raw.keys), moved(raw.tempos);
    raw.notes = std::move(notes);
    raw.bars = std::move(bars);
}

bool readMusicXml(const std::string& text, Score& out, std::string& why, const ReadOptions& options)
{
    out = Score{};
    out.format = "musicxml";
    XNode root;
    if (!parseXml(text, root, why)) return false;
    if (root.name == "score-timewise") return why = "This MusicXML is timewise (measures holding parts); only partwise scores are read.", false;
    if (root.name != "score-partwise")
        return why = "Not a MusicXML score: its root element is <" + root.name + ">, not <score-partwise>.", false;
    std::map<std::string, std::string> partNames;
    if (const XNode* pl = root.child("part-list"))
        for (const XNode& sp : pl->kids)
            if (sp.name == "score-part") partNames[sp.attr("id")] = sp.childText("part-name");
    Raw raw;
    int graces = 0, cues = 0, unmatchedTies = 0;
    int dynamicMarks = 0, jumps = 0;
    std::vector<MeasureMark> marks;  // the first part's measures
    bool firstPart = true;
    std::vector<double> firstLengths;
    auto where = [&](const std::string& part, const std::string& label) { return "part " + part + ", measure " + label; };
    for (const XNode& p : root.kids) {
        if (p.name != "part") continue;
        const int partNo = int(out.parts.size()) + 1;
        Part part;
        part.id = p.attr("id");
        part.name = partNames.count(part.id) ? partNames[part.id] : std::string();
        if (part.name.empty()) part.name = part.id.empty() ? "Part " + std::to_string(partNo) : part.id;
        out.parts.push_back(part);
        double divisions = 0;
        bool assumedDivisions = false;
        // 2026-12-23: the part's dynamics by time: levels (a <sound dynamics>, or a mark: p, mf, ff) and hairpins. A
        // note with no dynamics of its own takes the level in force when it starts (90 before the first: MusicXML's
        // dynamics 100, forte, is MIDI velocity 90); along a hairpin the level runs to the next mark's.
        struct Hairpin {
            double from = 0, to = 0;
            bool louder = true;
        };
        std::vector<std::pair<double, double>> levels;
        std::vector<Hairpin> hairpins;
        std::map<std::string, std::pair<double, bool>> openHairpin;  // by its number
        const size_t firstNote = raw.notes.size();
        std::vector<char> ownDynamics;  // per raw note of this part
        std::vector<int> ending;        // the numbered ending open now (the first part's)
        int numerator = 4, denominator = 4;
        double partBeat = 0;
        std::map<int, size_t> openTie;  // pitch -> the raw note a tie runs on from
        int measureIndex = 0;
        std::vector<double> lengths;
        for (const XNode& m : p.kids) {
            if (m.name != "measure") continue;
            const std::string label = m.attr("number").empty() ? std::to_string(measureIndex + 1) : m.attr("number");
            double pos = 0, maxPos = 0, lastStart = 0;
            auto beatsOf = [&](double div) { return div / divisions; };
            auto needDivisions = [&]() {
                if (divisions <= 0) {
                    divisions = 1;
                    assumedDivisions = true;
                }
            };
            auto readDuration = [&](const XNode& n, double& d) {
                bool ok = false;
                const std::string t = n.childText("duration");
                d = toNumber(t, ok);
                if (!ok || d < 0) {
                    why = fmt("The MusicXML %s (line %d): <%s> has %s.", where(part.id, label).c_str(), lineAt(text, n.at), n.name.c_str(),
                              t.empty() ? "no <duration>" : ("a duration that is not a number: \"" + t + "\"").c_str());
                    return false;
                }
                return true;
            };
            auto readSound = [&](const XNode& snd) {
                bool ok = false;
                const double tempo = toNumber(snd.attr("tempo"), ok);
                if (ok && tempo > 0) {
                    needDivisions();
                    raw.tempos.push_back(TempoChange{partBeat + beatsOf(pos), 1, tempo, 0});
                }
                const double dyn = toNumber(snd.attr("dynamics"), ok);
                if (ok && dyn >= 0) {
                    needDivisions();
                    levels.push_back({partBeat + beatsOf(pos), dyn * 0.9});
                }
                if (!snd.attr("dacapo").empty() || !snd.attr("dalsegno").empty() || !snd.attr("tocoda").empty()) ++jumps;
            };
            if (firstPart) {
                marks.emplace_back();
                marks.back().ending = ending;
            }
            bool endingCloses = false;
            for (const XNode& c : m.kids) {
                if (c.name == "attributes") {
                    if (const std::string dv = c.childText("divisions"); !dv.empty()) {
                        bool ok = false;
                        const double v = toNumber(dv, ok);
                        if (!ok || v <= 0) return why = fmt("The MusicXML %s: divisions \"%s\" is not a number above 0.", where(part.id, label).c_str(), dv.c_str()), false;
                        divisions = v;
                    }
                    needDivisions();
                    const double at = partBeat + beatsOf(pos);
                    for (const XNode& k : c.kids) {
                        if (k.name == "key") {
                            bool ok = false;
                            const double f = toNumber(k.childText("fifths"), ok);
                            if (ok && f >= -7 && f <= 7 && firstPart) raw.keys.push_back(KeyChange{at, 1, int(std::lround(f)), k.childText("mode") == "minor"});
                        } else if (k.name == "time") {
                            if (k.child("senza-misura")) continue;
                            // Composite beats ("3+2") added up.
                            int beats = 0;
                            std::string bt = k.childText("beats");
                            for (size_t a = 0; a < bt.size();) {
                                const size_t plus = bt.find('+', a);
                                beats += std::atoi(bt.substr(a, plus == std::string::npos ? std::string::npos : plus - a).c_str());
                                if (plus == std::string::npos) break;
                                a = plus + 1;
                            }
                            const int type = std::atoi(k.childText("beat-type").c_str());
                            if (beats <= 0 || type <= 0) {
                                out.notes.push_back(fmt("%s: a time signature \"%s/%s\" left out", where(part.id, label).c_str(), bt.c_str(), k.childText("beat-type").c_str()));
                                continue;
                            }
                            numerator = beats;
                            denominator = type;
                            if (firstPart) raw.times.push_back(TimeChange{at, 1, beats, type});
                        }
                    }
                } else if (c.name == "note") {
                    if (c.child("grace")) {
                        ++graces;
                        continue;
                    }
                    if (c.child("cue")) {
                        ++cues;
                        continue;
                    }
                    needDivisions();
                    double dur = 0;
                    if (!readDuration(c, dur)) return false;
                    const bool chord = c.child("chord") != nullptr;
                    const double start = chord ? lastStart : pos;
                    if (!chord) {
                        lastStart = pos;
                        pos += dur;
                    }
                    maxPos = std::max(maxPos, start + dur);
                    RawNote rn;
                    rn.start = partBeat + beatsOf(start);
                    rn.dur = beatsOf(dur);
                    rn.part = partNo;
                    rn.measure = measureIndex;
                    rn.voice = 1;
                    if (const std::string v = c.childText("voice"); !v.empty()) rn.voice = std::max(1, std::atoi(v.c_str()));
                    if (c.child("rest")) {
                        rn.pitch = -1;
                        raw.notes.push_back(rn);
                        continue;
                    }
                    const XNode* pitch = c.child("pitch");
                    std::string step, octave;
                    double alter = 0;
                    if (pitch) {
                        step = pitch->childText("step");
                        octave = pitch->childText("octave");
                        bool ok = false;
                        alter = toNumber(pitch->childText("alter"), ok);
                        if (!ok) alter = 0;
                    } else if (const XNode* un = c.child("unpitched")) {
                        step = un->childText("display-step");
                        octave = un->childText("display-octave");
                    } else {
                        return why = fmt("The MusicXML %s (line %d): a note with neither <pitch> nor <rest>.", where(part.id, label).c_str(), lineAt(text, c.at)), false;
                    }
                    static const char* const steps = "CDEFGAB";
                    static const int semis[] = {0, 2, 4, 5, 7, 9, 11};
                    const char* sp = step.size() == 1 ? std::strchr(steps, step[0]) : nullptr;
                    bool okOct = false;
                    const double oct = toNumber(octave, okOct);
                    if (!sp || !*sp || !okOct || oct < -1 || oct > 9)
                        return why = fmt("The MusicXML %s (line %d): a pitch with step \"%s\" and octave \"%s\" (a step is A to G, an octave 0 to 9).",
                                         where(part.id, label).c_str(), lineAt(text, c.at), step.c_str(), octave.c_str()), false;
                    const int midi = int((oct + 1) * 12) + semis[sp - steps] + int(std::lround(alter));
                    if (midi < 0 || midi > 127)
                        return why = fmt("The MusicXML %s (line %d): the pitch %s%s comes to MIDI %d, outside 0..127.", where(part.id, label).c_str(),
                                         lineAt(text, c.at), step.c_str(), octave.c_str(), midi), false;
                    rn.pitch = midi;
                    bool ok = false;
                    const double dyn = toNumber(c.attr("dynamics"), ok);
                    const bool own = ok && dyn >= 0;
                    rn.vel = own ? std::clamp(int(std::lround(dyn * 0.9)), 1, 127) : 90;
                    bool tieStart = false, tieStop = false;
                    auto tieKind = [&](const std::string& type) {
                        if (type == "start" || type == "continue") tieStart = true;
                        if (type == "stop" || type == "continue") tieStop = true;
                    };
                    for (const XNode& k : c.kids)
                        if (k.name == "tie") tieKind(k.attr("type"));
                    if (!tieStart && !tieStop)  // only the drawn tie (<notations><tied>) given
                        if (const XNode* nt = c.child("notations"))
                            for (const XNode& k : nt->kids)
                                if (k.name == "tied") tieKind(k.attr("type"));
                    if (tieStop) {
                        auto it = openTie.find(midi);
                        if (it != openTie.end() && std::abs(raw.notes[it->second].start + raw.notes[it->second].dur - rn.start) < 1e-6) {
                            raw.notes[it->second].dur += rn.dur;
                            if (!tieStart) openTie.erase(it);
                            continue;
                        }
                        ++unmatchedTies;
                    }
                    raw.notes.push_back(rn);
                    ownDynamics.resize(raw.notes.size() - firstNote, 1);  // rests and the like before it: nothing to set
                    ownDynamics.back() = own;
                    if (tieStart) openTie[midi] = raw.notes.size() - 1;
                    else openTie.erase(midi);
                } else if (c.name == "backup" || c.name == "forward") {
                    needDivisions();
                    double dur = 0;
                    if (!readDuration(c, dur)) return false;
                    if (c.name == "backup") {
                        pos -= dur;
                        if (pos < -1e-9) {
                            out.notes.push_back(where(part.id, label) + ": a <backup> to before the measure's start, held at its start");
                            pos = 0;
                        }
                    } else {
                        pos += dur;
                        maxPos = std::max(maxPos, pos);
                    }
                } else if (c.name == "direction") {
                    const XNode* snd = c.child("sound");
                    if (snd) readSound(*snd);
                    bool okDyn = false;
                    const bool soundLevel = snd && toNumber(snd->attr("dynamics"), okDyn) >= 0 && okDyn;
                    for (const XNode& dt : c.kids) {
                        if (dt.name != "direction-type") continue;
                        needDivisions();
                        const double at = partBeat + beatsOf(pos);
                        if (const XNode* mt = dt.child("metronome"); !snd && mt && mt->childText("beat-unit") == "quarter") {
                            bool ok = false;
                            const double pm = toNumber(mt->childText("per-minute"), ok);
                            if (ok && pm > 0) raw.tempos.push_back(TempoChange{at, 1, pm, 0});
                        }
                        // 2026-12-23: a dynamic mark with no <sound> of its own (p, mf, ff), and hairpins.
                        if (const XNode* dy = dt.child("dynamics"); dy && !soundLevel)
                            for (const XNode& mark : dy->kids)
                                if (const int v = dynamicVelocity(mark.name)) {
                                    levels.push_back({at, double(v)});
                                    ++dynamicMarks;
                                    break;
                                }
                        if (const XNode* wedge = dt.child("wedge")) {
                            const std::string type = wedge->attr("type"), number = wedge->attr("number").empty() ? "1" : wedge->attr("number");
                            if (type == "crescendo" || type == "diminuendo") openHairpin[number] = {at, type == "crescendo"};
                            else if (type == "stop") {
                                if (auto it = openHairpin.find(number); it != openHairpin.end()) {
                                    if (at > it->second.first + kEps) hairpins.push_back({it->second.first, at, it->second.second});
                                    openHairpin.erase(it);
                                }
                            }
                        }
                    }
                } else if (c.name == "sound") {
                    readSound(c);
                } else if (c.name == "barline" && firstPart) {
                    // 2026-12-23: repeats and their numbered endings.
                    MeasureMark& mark = marks.back();
                    if (const XNode* rp = c.child("repeat")) {
                        if (rp->attr("direction") == "forward") mark.forward = true;
                        else if (rp->attr("direction") == "backward") {
                            mark.backward = true;
                            const int times = std::atoi(rp->attr("times").c_str());
                            mark.times = times >= 2 && times <= 100 ? times : 2;
                        }
                    }
                    if (const XNode* en = c.child("ending")) {
                        const std::string type = en->attr("type");
                        if (type == "start") {
                            ending.clear();
                            std::string numbers = en->attr("number");
                            for (char& ch : numbers)
                                if (ch == ',') ch = ' ';
                            std::istringstream in(numbers);
                            for (int k = 0; in >> k;)
                                if (k >= 1 && k <= 100) ending.push_back(k);
                            mark.ending = ending;
                        } else if (type == "stop" || type == "discontinue") {
                            endingCloses = true;
                        }
                    }
                }
            }
            needDivisions();
            double length = beatsOf(maxPos);
            if (length <= kEps) length = 4.0 * numerator / denominator;  // an empty measure: as long as its time signature
            if (firstPart) {
                Bar b;
                b.label = label;
                b.start = partBeat;
                b.length = length;
                b.numerator = numerator;
                b.denominator = denominator;
                raw.bars.push_back(b);
                if (raw.bars.size() > kMaxBars) return why = fmt("more than %zu measures: not read.", kMaxBars), false;
            }
            lengths.push_back(length);
            partBeat += length;
            ++measureIndex;
            if (endingCloses) ending.clear();
            if (raw.notes.size() > kMaxEvents) return why = fmt("more than %zu notes and rests: not read.", kMaxEvents), false;
        }
        // 2026-12-23: the levels by time onto the part's notes.
        if (!levels.empty() || !hairpins.empty()) {
            std::stable_sort(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            std::sort(hairpins.begin(), hairpins.end(), [](const Hairpin& a, const Hairpin& b) { return a.from < b.from; });
            auto levelAt = [&](double t) {
                double v = 90;
                for (const auto& [at, level] : levels) {
                    if (at > t + 1e-6) break;
                    v = level;
                }
                return v;
            };
            // A hairpin runs from the level where it starts to the next mark at or just after its end (within a beat)
            // when that mark goes its way, else one step (16) louder or softer; that level then holds.
            struct Slope {
                double from, to, v0, v1;
            };
            std::vector<Slope> slopes;
            for (const Hairpin& h : hairpins) {
                const double v0 = levelAt(h.from);
                double v1 = std::clamp(v0 + (h.louder ? 16.0 : -16.0), 1.0, 127.0);
                bool marked = false;
                for (const auto& [at, level] : levels)
                    if (at >= h.to - 1e-6 && at <= h.to + 1 + 1e-6 && (h.louder ? level > v0 : level < v0)) {
                        v1 = level, marked = true;
                        break;
                    }
                slopes.push_back({h.from, h.to, v0, v1});
                if (!marked) {
                    levels.push_back({h.to, v1});
                    std::stable_sort(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                }
            }
            for (size_t i = firstNote; i < raw.notes.size(); ++i) {
                RawNote& n = raw.notes[i];
                if (n.rest() || (i - firstNote < ownDynamics.size() && ownDynamics[i - firstNote])) continue;
                double v = levelAt(n.start);
                for (const Slope& sl : slopes)
                    if (n.start >= sl.from - 1e-6 && n.start < sl.to - 1e-6) v = sl.v0 + (sl.v1 - sl.v0) * (n.start - sl.from) / (sl.to - sl.from);
                n.vel = std::clamp(int(std::lround(v)), 1, 127);
            }
        }
        if (assumedDivisions) out.notes.push_back("part " + part.id + " gives no <divisions> before its first duration: 1 a quarter note assumed");
        if (firstPart) firstLengths = lengths;
        else if (lengths.size() != firstLengths.size()) out.notes.push_back(fmt("part %s has %zu measures, the first part %zu: the bars are the first part's", part.id.c_str(), lengths.size(), firstLengths.size()));
        else
            for (size_t k = 0; k < lengths.size(); ++k)
                if (std::abs(lengths[k] - firstLengths[k]) > 1e-6) {
                    out.notes.push_back(fmt("part %s's measure %zu is %s beats, the first part's %s: the bars are the first part's", part.id.c_str(), k + 1,
                                            num(lengths[k]).c_str(), num(firstLengths[k]).c_str()));
                    break;
                }
        if (!openTie.empty()) out.notes.push_back(fmt("part %s: %zu ties that never stop", part.id.c_str(), openTie.size()));
        firstPart = false;
    }
    if (out.parts.empty()) return why = "The MusicXML score has no <part>.", false;
    if (raw.bars.empty()) return why = "The MusicXML score has no <measure> in its first part.", false;
    if (graces) out.notes.push_back(fmt("%d grace notes left out (they take no time)", graces));
    if (cues) out.notes.push_back(fmt("%d cue notes left out", cues));
    if (unmatchedTies) out.notes.push_back(fmt("%d tie ends with no tie start: read as notes of their own", unmatchedTies));
    if (dynamicMarks) out.notes.push_back(fmt("%d dynamic marks read as velocities (pp 33, p 49, mp 64, mf 80, f 96, ff 112)", dynamicMarks));
    // 2026-12-23: repeats played out, so time runs as the piece is heard.
    bool repeats = false;
    for (const MeasureMark& m : marks) repeats = repeats || m.backward || !m.ending.empty();
    if (repeats && marks.size() == raw.bars.size()) {
        if (!options.expandRepeats) {
            out.notes.push_back("repeats are in the score and were not played out (repeats=written): the bars are the written ones");
        } else {
            const std::vector<int> order = playOrder(marks);
            if (order.size() > kMaxBars) return why = fmt("more than %zu measures with the repeats played out: not read.", kMaxBars), false;
            if (order.size() != marks.size() || !std::is_sorted(order.begin(), order.end())) {
                const size_t written = raw.bars.size();
                playOut(raw, order);
                out.notes.push_back(fmt("repeats played out: %zu written measures are %zu bars as played (each bar's label is its written number)", written, order.size()));
            }
        }
    }
    if (jumps) out.notes.push_back("D.C. / D.S. / coda jumps are in the score and are not followed");
    return finish(raw, out, why);
}

// ---- .mxl: a zip holding the MusicXML -------------------------------------------------------------------------------

namespace {

unsigned le16(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1]) << 8; }
unsigned le32(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24; }

struct ZipEntry {
    std::string name;
    unsigned method = 0, flags = 0, crc = 0;
    size_t csize = 0, usize = 0, local = 0;
};

bool zipEntries(const std::string& bytes, std::vector<ZipEntry>& out, std::string& why)
{
    const auto* d = reinterpret_cast<const unsigned char*>(bytes.data());
    const size_t size = bytes.size();
    if (size < 22) return why = "The .mxl file is too short to be a zip.", false;
    size_t eocd = std::string::npos;
    const size_t lowest = size > 22 + 65535 ? size - 22 - 65535 : 0;
    for (size_t p = size - 22 + 1; p-- > lowest;)
        if (le32(d + p) == 0x06054b50) {
            eocd = p;
            break;
        }
    if (eocd == std::string::npos) return why = "The .mxl file is not a whole zip: its end of central directory is missing (cut off?).", false;
    const unsigned count = le16(d + eocd + 10);
    const size_t cdSize = le32(d + eocd + 12), cdOff = le32(d + eocd + 16);
    if (cdOff > size || cdSize > size - cdOff) return why = "The .mxl zip's central directory lies outside the file (cut off?).", false;
    size_t p = cdOff;
    for (unsigned k = 0; k < count; ++k) {
        if (p + 46 > cdOff + cdSize || le32(d + p) != 0x02014b50) return why = fmt("The .mxl zip's central directory entry %u is broken.", k + 1), false;
        ZipEntry e;
        e.flags = le16(d + p + 8);
        e.method = le16(d + p + 10);
        e.crc = le32(d + p + 16);
        e.csize = le32(d + p + 20);
        e.usize = le32(d + p + 24);
        const size_t nlen = le16(d + p + 28), elen = le16(d + p + 30), clen = le16(d + p + 32);
        e.local = le32(d + p + 42);
        if (p + 46 + nlen > size) return why = fmt("The .mxl zip's central directory entry %u is cut off.", k + 1), false;
        e.name.assign(reinterpret_cast<const char*>(d + p + 46), nlen);
        out.push_back(e);
        p += 46 + nlen + elen + clen;
    }
    return true;
}

bool zipRead(const std::string& bytes, const ZipEntry& e, std::string& out, std::string& why)
{
    const auto* d = reinterpret_cast<const unsigned char*>(bytes.data());
    const size_t size = bytes.size();
    if (e.flags & 1) return why = "The .mxl entry " + e.name + " is encrypted.", false;
    if (e.local > size || size - e.local < 30 || le32(d + e.local) != 0x04034b50) return why = "The .mxl entry " + e.name + "'s local header is missing (cut off?).", false;
    const size_t data = e.local + 30 + le16(d + e.local + 26) + le16(d + e.local + 28);
    if (data > size || e.csize > size - data) return why = "The .mxl entry " + e.name + " is cut off.", false;
    if (e.usize > kMaxFile * 4) return why = "The .mxl entry " + e.name + " says it unpacks to more than 256 MB: not read.", false;
    if (e.method == 8 && e.usize > e.csize * 1100 + 1024)  // deflate packs at most about 1032 to 1
        return why = "The .mxl entry " + e.name + " says it unpacks to far more than its packed data can hold (damaged).", false;
    if (e.method == 0) {
        if (e.csize != e.usize) return why = "The .mxl entry " + e.name + " is stored but its two sizes differ.", false;
        out.assign(bytes, data, e.csize);
    } else if (e.method == 8) {
        out.assign(e.usize, '\0');
        z_stream zs;
        std::memset(&zs, 0, sizeof zs);
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return why = "The zlib inflater could not start.", false;
        zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(d + data));
        zs.avail_in = uInt(e.csize);
        char spare = 0;
        zs.next_out = reinterpret_cast<Bytef*>(e.usize ? out.data() : &spare);
        zs.avail_out = uInt(e.usize ? e.usize : 1);
        const int r = inflate(&zs, Z_FINISH);
        const size_t made = zs.total_out;
        inflateEnd(&zs);
        if (r != Z_STREAM_END || made != e.usize) return why = "The .mxl entry " + e.name + " does not unpack (its compressed data is broken).", false;
    } else {
        return why = fmt("The .mxl entry %s is packed with method %u; only stored (0) and deflated (8) are read.", e.name.c_str(), e.method), false;
    }
    const unsigned crc = unsigned(crc32(0L, reinterpret_cast<const Bytef*>(out.data()), uInt(out.size())));
    if (crc != e.crc) return why = "The .mxl entry " + e.name + " fails its checksum (the file is damaged).", false;
    return true;
}

}  // namespace

bool readMxl(const std::string& bytes, Score& out, std::string& why, const ReadOptions& options)
{
    out = Score{};
    std::vector<ZipEntry> entries;
    if (!zipEntries(bytes, entries, why)) return false;
    auto find = [&](const std::string& n) -> const ZipEntry* {
        for (const ZipEntry& e : entries)
            if (e.name == n) return &e;
        return nullptr;
    };
    std::string scoreName;
    if (const ZipEntry* c = find("META-INF/container.xml")) {
        std::string text;
        if (!zipRead(bytes, *c, text, why)) return false;
        XNode root;
        if (!parseXml(text, root, why)) return why = "The .mxl's META-INF/container.xml: " + why, false;
        if (const XNode* rfs = root.child("rootfiles"))
            for (const XNode& rf : rfs->kids)
                if (rf.name == "rootfile" && (rf.attr("media-type").empty() || rf.attr("media-type") == "application/vnd.recordare.musicxml+xml")) {
                    scoreName = rf.attr("full-path");
                    break;
                }
    }
    if (scoreName.empty())
        for (const ZipEntry& e : entries) {
            const auto dot = e.name.rfind('.');
            const std::string ext = dot == std::string::npos ? std::string() : e.name.substr(dot);
            if (e.name.rfind("META-INF/", 0) != 0 && (ext == ".xml" || ext == ".musicxml")) {
                scoreName = e.name;
                break;
            }
        }
    const ZipEntry* e = scoreName.empty() ? nullptr : find(scoreName);
    if (!e) return why = scoreName.empty() ? "The .mxl holds no MusicXML score." : "The .mxl's container names " + scoreName + ", which it does not hold.", false;
    std::string text;
    if (!zipRead(bytes, *e, text, why)) return false;
    if (!readMusicXml(text, out, why, options)) return false;
    out.notes.push_back("read from " + scoreName + " inside the .mxl");
    return true;
}

bool readMusic(const std::string& bytes, const std::string& fileName, Score& out, std::string& why, const ReadOptions& options)
{
    bool ok = false;
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "MThd", 4) == 0) ok = readMidi(bytes, out, why);
    else if (bytes.size() >= 4 && std::memcmp(bytes.data(), "PK\x03\x04", 4) == 0) ok = readMxl(bytes, out, why, options);
    else {
        const size_t lt = bytes.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
        if (lt != std::string::npos && bytes[lt] == '<') ok = readMusicXml(bytes, out, why, options);
        else if (bytes.empty()) why = "The file is empty.";
        else why = "Not a MIDI file, MusicXML or .mxl: its first bytes are none of these (MThd, a zip, XML).";
    }
    if (!ok) {
        if (!fileName.empty()) why = fileName + ": " + why;
        return false;
    }
    out.source = fileName;
    return true;
}

bool readMusicFile(const std::string& pathUtf8, Score& out, std::string& why, const ReadOptions& options)
{
    std::error_code ec;
    const std::filesystem::path path(pathUtf8);
    const std::string name = path.filename().string();
    if (!std::filesystem::is_regular_file(path, ec)) return why = "There is no file " + pathUtf8 + ".", false;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxFile) return why = name + " is larger than 64 MB: not read as a score.", false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return why = "Cannot open " + pathUtf8 + ".", false;
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!readMusic(bytes, name, out, why, options)) return false;
    if (out.name.empty()) out.name = nameFromFile(pathUtf8);
    return true;
}

// ---- text ------------------------------------------------------------------------------------------------------------

int Score::noteCount() const
{
    return int(std::count_if(events.begin(), events.end(), [](const Event& e) { return !e.rest(); }));
}
int Score::restCount() const { return int(events.size()) - noteCount(); }

std::string keyName(int fifths, bool minor)
{
    static const char* const major[] = {"Cb", "Gb", "Db", "Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#", "C#"};
    static const char* const minorK[] = {"Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#", "C#", "G#", "D#", "A#"};
    const int k = std::clamp(fifths, -7, 7) + 7;
    return std::string(minor ? minorK[k] : major[k]) + (minor ? " minor" : " major");
}

std::string summary(const Score& s)
{
    std::string t = s.name.empty() ? std::string("score") : s.name;
    t += " (" + s.format + (s.source.empty() ? "" : ", " + s.source) + "): ";
    t += std::to_string(s.parts.size()) + (s.parts.size() == 1 ? " part" : " parts");
    std::set<std::pair<int, int>> voices;
    for (const Event& e : s.events) voices.insert({e.part, e.voice});
    if (voices.size() > s.parts.size()) t += " (" + std::to_string(voices.size()) + " voices)";
    auto count = [](size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
    t += ", " + count(s.bars.size(), "bar", "bars") + ", " + count(size_t(s.noteCount()), "note", "notes") + ", " +
         count(size_t(s.restCount()), "rest", "rests") + "; time ";
    for (size_t i = 0; i < s.times.size(); ++i)
        t += (i ? ", " : "") + std::to_string(s.times[i].numerator) + "/" + std::to_string(s.times[i].denominator) + (i ? " (bar " + std::to_string(s.times[i].bar) + ")" : "");
    t += "; key ";
    if (s.keys.empty()) t += "not given";
    for (size_t i = 0; i < s.keys.size(); ++i)
        t += (i ? ", " : "") + keyName(s.keys[i].fifths, s.keys[i].minor) + (i ? " (bar " + std::to_string(s.keys[i].bar) + ")" : "");
    t += "; tempo ";
    for (size_t i = 0; i < s.tempos.size(); ++i)
        t += (i ? ", " : "") + num(s.tempos[i].bpm) + (i ? " (bar " + std::to_string(s.tempos[i].bar) + ")" : "");
    t += " bpm; " + num(s.length) + " beats, " + num(s.lengthSeconds) + " s";
    int lo = 128, hi = -1;
    for (const Event& e : s.events)
        if (!e.rest()) lo = std::min(lo, e.pitch), hi = std::max(hi, e.pitch);
    if (hi >= 0) t += "; pitches " + std::to_string(lo) + ".." + std::to_string(hi);
    return t;
}

namespace {

json::Value nums(std::initializer_list<double> v)
{
    json::Value a = json::Value::array();
    for (double x : v) a.push(json::Value::number(x));
    return a;
}

json::Value scoreJson(const Score& s)
{
    using json::Value;
    Value o = Value::object();
    o.set("name", Value::string(s.name));
    o.set("source", Value::string(s.source));
    o.set("format", Value::string(s.format));
    o.set("midiFormat", Value::number(s.midiFormat));
    o.set("ppq", Value::number(s.ticksPerQuarter));
    Value parts = Value::array();
    for (const Part& p : s.parts) {
        Value pj = Value::object();
        pj.set("id", Value::string(p.id));
        pj.set("name", Value::string(p.name));
        parts.push(pj);
    }
    o.set("parts", parts);
    Value bars = Value::array();
    for (const Bar& b : s.bars) {
        Value bj = nums({b.start, b.length, double(b.numerator), double(b.denominator)});
        bj.push(Value::string(b.label));
        bars.push(bj);
    }
    o.set("bars", bars);
    Value times = Value::array(), keys = Value::array(), tempos = Value::array(), events = Value::array(), notes = Value::array();
    for (const TimeChange& t : s.times) times.push(nums({t.start, double(t.numerator), double(t.denominator)}));
    for (const KeyChange& k : s.keys) keys.push(nums({k.start, double(k.fifths), k.minor ? 1.0 : 0.0}));
    for (const TempoChange& t : s.tempos) tempos.push(nums({t.start, t.bpm}));
    for (const Event& e : s.events) events.push(nums({e.start, e.duration, double(e.pitch), double(e.velocity), double(e.part), double(e.voice)}));
    for (const std::string& n : s.notes) notes.push(Value::string(n));
    o.set("times", times);
    o.set("keys", keys);
    o.set("tempos", tempos);
    o.set("events", events);
    o.set("notes", notes);
    return o;
}

// The score back from its JSON: what was written (bars, changes, events); the rest (bar numbers, beats, seconds) is
// worked out again the way the readers do.
bool scoreFrom(const json::Value& o, Score& s, std::string& why)
{
    s = Score{};
    s.name = o.str("name");
    s.source = o.str("source");
    s.format = o.str("format");
    s.midiFormat = int(o.num("midiFormat", -1));
    s.ticksPerQuarter = int(o.num("ppq", 0));
    auto arr = [&](const char* k) -> const std::vector<json::Value>* {
        const json::Value* v = o.get(k);
        return v && v->isArray() ? &v->items : nullptr;
    };
    auto at = [](const json::Value& a, size_t i) { return i < a.items.size() && a.items[i].isNumber() ? a.items[i].n : 0.0; };
    if (const auto* p = arr("parts"))
        for (const json::Value& v : *p) s.parts.push_back(Part{v.str("id"), v.str("name")});
    Raw raw;
    if (const auto* b = arr("bars"))
        for (const json::Value& v : *b) {
            Bar bar;
            bar.start = at(v, 0);
            bar.length = at(v, 1);
            bar.numerator = int(at(v, 2));
            bar.denominator = int(at(v, 3));
            bar.label = v.items.size() > 4 && v.items[4].isString() ? v.items[4].s : std::string();
            raw.bars.push_back(bar);
        }
    if (raw.bars.empty()) return why = "a kept score \"" + s.name + "\" has no bars", false;
    if (const auto* t = arr("times"))
        for (const json::Value& v : *t) raw.times.push_back(TimeChange{at(v, 0), 1, int(at(v, 1)), int(at(v, 2))});
    if (const auto* k = arr("keys"))
        for (const json::Value& v : *k) raw.keys.push_back(KeyChange{at(v, 0), 1, int(at(v, 1)), at(v, 2) != 0});
    if (const auto* t = arr("tempos"))
        for (const json::Value& v : *t) raw.tempos.push_back(TempoChange{at(v, 0), 1, at(v, 1), 0});
    if (const auto* e = arr("events"))
        for (const json::Value& v : *e)
            raw.notes.push_back(RawNote{at(v, 0), at(v, 1), int(at(v, 2)), int(at(v, 3)), int(at(v, 4)), int(at(v, 5)), -2 - int(raw.notes.size())});
    if (const auto* n = arr("notes"))
        for (const json::Value& v : *n)
            if (v.isString()) s.notes.push_back(v.s);
    const std::vector<std::string> kept = s.notes;
    if (!finish(raw, s, why)) return false;
    s.notes = kept;  // (finish says nothing new: the bars and time signatures are given)
    return true;
}

json::Value storeOf(const Document& doc)
{
    bool found = false;
    const std::string text = documentTextValue(doc, kDocumentKey, &found);
    if (found && !text.empty())
        if (auto v = json::parse(text); v && v->isObject()) return *v;
    json::Value o = json::Value::object();
    o.set("version", json::Value::number(1));
    o.set("scores", json::Value::array());
    return o;
}

}  // namespace

std::string toJson(const Score& s) { return json::write(scoreJson(s)); }

bool fromJson(const std::string& text, Score& out, std::string& why)
{
    auto v = json::parse(text, &why);
    if (!v || !v->isObject()) return why = "not a score's JSON" + (why.empty() ? std::string() : ": " + why), false;
    return scoreFrom(*v, out, why);
}

std::vector<int> filtered(const Score& s, const Filter& f)
{
    int part = f.part;
    if (!f.partName.empty()) {
        part = -1;
        for (size_t i = 0; i < s.parts.size(); ++i)
            if (s.parts[i].id == f.partName || s.parts[i].name == f.partName) part = int(i) + 1;
        if (part < 0) {
            bool ok = false;
            const double n = toNumber(f.partName, ok);
            part = ok ? int(n) : -1;
        }
    }
    const bool pitchRange = f.pitchMin >= 0 || f.pitchMax >= 0;
    std::vector<int> out;
    for (size_t i = 0; i < s.events.size(); ++i) {
        const Event& e = s.events[i];
        if (part && e.part != part) continue;
        if (f.voice && e.voice != f.voice) continue;
        if (f.barFrom && e.bar < f.barFrom) continue;
        if (f.barTo && e.bar > f.barTo) continue;
        if (e.rest()) {
            if (!f.rests || pitchRange) continue;
        } else {
            if (f.pitchMin >= 0 && e.pitch < f.pitchMin) continue;
            if (f.pitchMax >= 0 && e.pitch > f.pitchMax) continue;
        }
        out.push_back(int(i));
    }
    return out;
}

std::vector<std::string> scoreNames(const Document& doc)
{
    std::vector<std::string> out;
    const json::Value store = storeOf(doc);
    if (const json::Value* list = store.get("scores"); list && list->isArray())
        for (const json::Value& v : list->items) out.push_back(v.str("name"));
    return out;
}

bool findScore(const Document& doc, const std::string& name, Score& out)
{
    const json::Value store = storeOf(doc);
    if (const json::Value* list = store.get("scores"); list && list->isArray())
        for (const json::Value& v : list->items)
            if (v.str("name") == name) {
                std::string why;
                return scoreFrom(v, out, why);
            }
    return false;
}

void keepScore(Document& doc, const Score& s, const std::string& step)
{
    json::Value store = storeOf(doc);
    json::Value list = json::Value::array();
    bool replaced = false;
    if (const json::Value* old = store.get("scores"); old && old->isArray())
        for (const json::Value& v : old->items) {
            if (v.str("name") == s.name) {
                list.push(scoreJson(s));
                replaced = true;
            } else list.push(v);
        }
    if (!replaced) list.push(scoreJson(s));
    store.set("scores", list);
    doc.changeDocumentText(kDocumentKey, json::write(store), step);
}

bool removeScore(Document& doc, const std::string& name, const std::string& step)
{
    json::Value store = storeOf(doc);
    json::Value list = json::Value::array();
    bool found = false;
    if (const json::Value* old = store.get("scores"); old && old->isArray())
        for (const json::Value& v : old->items) {
            if (v.str("name") == name) found = true;
            else list.push(v);
        }
    if (!found) return false;
    store.set("scores", list);
    doc.changeDocumentText(kDocumentKey, list.items.empty() ? std::string() : json::write(store), step);
    return true;
}

std::string nameFromFile(const std::string& path)
{
    std::string n = std::filesystem::path(path).stem().string();
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    for (char& c : n)
        if (c == ' ' || c == '"' || c == '=') c = '_';  // a name typed on the command line
    return n.empty() ? std::string("music") : n;
}

}  // namespace dn::music

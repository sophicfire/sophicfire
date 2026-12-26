// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64B (docs/commands/batch64_music_space.md, "64B 分析节点"): the music analysis nodes (category Music). Each takes
// Read Music's Events (or Music Events' filtered ones) and, to know the time signatures, keys and tempi, its Bars:
//   music.bars       Bars and Beats: per bar the notes, density, strong beats and chords; every event's accent.
//   music.phrases    Phrases: the piece cut at rests, long notes and cadences.
//   music.motifs     Motifs: recurring interval-and-rhythm patterns with their inversions, retrogrades, augmentations ...
//                    and a mark (a polyline through x = start, y = pitch) per statement.
//   music.intervals  Interval Ratios: how often each interval (and its frequency ratio, 3:2 ...) occurs.
//   music.density    Density: notes a beat, pitch range and velocity per bar (or per step), and the curve as a polyline.
//   music.form       Form: sections (A, B, A' ...) by where material comes back; ABA, rondo, fugue entries.
//   music.summary    Structure Summary: all of these in one text (and JSON), as MCP's read_music op=summary gives it.
// The rules are in core/MusicAnalysis.{h,cpp}. Card 64C's music.map_* / music.layout_* nodes read these outputs.
#include <algorithm>
#include <cmath>

#include "core/MusicAnalysis.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "opennurbs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

[[maybe_unused]] const char* const kAnalysisWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Bars and Beats"), QT_TRANSLATE_NOOP("DNURBS", "Phrases"),        QT_TRANSLATE_NOOP("DNURBS", "Motifs"),
    QT_TRANSLATE_NOOP("DNURBS", "Interval Ratios"), QT_TRANSLATE_NOOP("DNURBS", "Density"),       QT_TRANSLATE_NOOP("DNURBS", "Form"),
    QT_TRANSLATE_NOOP("DNURBS", "Structure Summary"), QT_TRANSLATE_NOOP("DNURBS", "Notes"),       QT_TRANSLATE_NOOP("DNURBS", "Strong"),
    QT_TRANSLATE_NOOP("DNURBS", "Chords"),        QT_TRANSLATE_NOOP("DNURBS", "Accents"),         QT_TRANSLATE_NOOP("DNURBS", "Min Bars"),
    QT_TRANSLATE_NOOP("DNURBS", "Ending"),        QT_TRANSLATE_NOOP("DNURBS", "Min Notes"),       QT_TRANSLATE_NOOP("DNURBS", "Max Notes"),
    QT_TRANSLATE_NOOP("DNURBS", "Most"),          QT_TRANSLATE_NOOP("DNURBS", "Marks"),           QT_TRANSLATE_NOOP("DNURBS", "Motif"),
    QT_TRANSLATE_NOOP("DNURBS", "Relation"),      QT_TRANSLATE_NOOP("DNURBS", "Interval"),        QT_TRANSLATE_NOOP("DNURBS", "Ratio"),
    QT_TRANSLATE_NOOP("DNURBS", "Share"),         QT_TRANSLATE_NOOP("DNURBS", "Range"),           QT_TRANSLATE_NOOP("DNURBS", "Velocity"),
    QT_TRANSLATE_NOOP("DNURBS", "Peak"),          QT_TRANSLATE_NOOP("DNURBS", "Similarity"),      QT_TRANSLATE_NOOP("DNURBS", "Sections"),
    QT_TRANSLATE_NOOP("DNURBS", "Label"),         QT_TRANSLATE_NOOP("DNURBS", "Bar Labels"),      QT_TRANSLATE_NOOP("DNURBS", "Entries"),
    QT_TRANSLATE_NOOP("DNURBS", "Summary"),       QT_TRANSLATE_NOOP("DNURBS", "JSON")};

std::unique_ptr<ON_PointCloud> cloudOf(const std::vector<ON_3dPoint>& pts)
{
    auto cloud = std::make_unique<ON_PointCloud>();
    cloud->m_P.Reserve(int(pts.size()));
    for (const ON_3dPoint& p : pts) cloud->m_P.Append(p);
    cloud->BoundingBox();
    return cloud;
}

// A polyline through `pts` (two points at least: a single point is drawn as a short level line).
GeomPtr polylineOf(std::vector<ON_3dPoint> pts)
{
    if (pts.size() == 1) pts.push_back(pts[0] + ON_3dVector(0.25, 0, 0));
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return GeomPtr(new ON_PolylineCurve(pl));
}

// The score again from Read Music's Events and Bars (their point attributes), so the analysis also works on Music
// Events' filtered events. Without Bars, bars are made from the events' bar numbers and 4/4 assumed (a warning).
bool scoreOf(const Data& events, const Data& barsIn, std::vector<std::string>* warnings, music::Score& s, std::string& error)
{
    const Value* gv = events.empty() ? nullptr : &events[0];
    const auto* g = gv ? gv->asGeometry() : nullptr;
    const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
    const Column* cStart = have ? have->find("start") : nullptr;
    const Column* cDur = have ? have->find("duration") : nullptr;
    const Column* cPitch = have ? have->find("pitch") : nullptr;
    const Column* cPart = have ? have->find("part") : nullptr;
    const Column* cVoice = have ? have->find("voice") : nullptr;
    const Column* cBar = have ? have->find("bar") : nullptr;
    if (!cStart || !cDur || !cPitch || !cPart || !cVoice || !cBar)
        return error = tr("Events takes Read Music's Events (a point cloud carrying start, duration, pitch, part, voice and bar)."), false;
    const Column* cVel = have->find("velocity");
    const Column* cBeat = have->find("beat");
    const Column* cSec = have->find("seconds");
    const Column* cSecLen = have->find("seconds_length");
    const Column* cPartName = have->find("part_name");
    if (const Column* name = have->find("score"); name && name->type == AType::Text && !name->txt.empty()) s.name = name->txt[0];
    const size_t n = cStart->size();
    int parts = 0;
    for (size_t i = 0; i < n; ++i) {
        music::Event e;
        e.start = cStart->num[i];
        e.duration = cDur->num[i];
        e.pitch = int(cPitch->ints[i]);
        e.velocity = cVel ? int(cVel->ints[i]) : (e.pitch < 0 ? 0 : 90);
        e.part = int(cPart->ints[i]);
        e.voice = int(cVoice->ints[i]);
        e.bar = int(cBar->ints[i]);
        e.beat = cBeat ? cBeat->num[i] : 0;
        e.seconds = cSec ? cSec->num[i] : 0;
        e.secondsLength = cSecLen ? cSecLen->num[i] : 0;
        if (!std::isfinite(e.start) || !std::isfinite(e.duration) || e.duration < 0 || e.bar < 1 || e.part < 1 || e.pitch > 127)
            return error = tr("Event %1 does not read as a note or rest (start, duration, pitch, part or bar out of range).", (long long)i + 1), false;
        parts = std::max(parts, e.part);
        s.events.push_back(e);
    }
    s.parts.resize(size_t(parts));
    for (size_t i = 0; i < n; ++i)
        if (cPartName && s.parts[size_t(s.events[i].part) - 1].name.empty()) s.parts[size_t(s.events[i].part) - 1].name = cPartName->txt[i];
    std::stable_sort(s.events.begin(), s.events.end(), [](const music::Event& x, const music::Event& y) {
        if (std::abs(x.start - y.start) > 1e-9) return x.start < y.start;
        if (x.part != y.part) return x.part < y.part;
        if (x.voice != y.voice) return x.voice < y.voice;
        return x.pitch < y.pitch;
    });
    // Bars: from Read Music's Bars, else made from the events.
    const Value* bv = barsIn.empty() ? nullptr : &barsIn[0];
    const auto* bg = bv ? bv->asGeometry() : nullptr;
    const AttrPtr bars = bg && *bg ? attributesOf(*bg) : nullptr;
    const Column* bStart = bars ? bars->find("start") : nullptr;
    const Column* bLen = bars ? bars->find("length") : nullptr;
    const Column* bNum = bars ? bars->find("numerator") : nullptr;
    const Column* bDen = bars ? bars->find("denominator") : nullptr;
    if (bStart && bLen && bNum && bDen) {
        const Column* bLabel = bars->find("label");
        const Column* bTempo = bars->find("tempo");
        const Column* bFifths = bars->find("key_fifths");
        const Column* bMode = bars->find("key_mode");
        const Column* bSec = bars->find("seconds");
        for (size_t i = 0; i < bStart->size(); ++i) {
            music::Bar b;
            b.number = int(i) + 1;
            b.label = bLabel ? bLabel->txt[i] : std::to_string(i + 1);
            b.start = bStart->num[i], b.length = bLen->num[i];
            b.numerator = int(bNum->ints[i]), b.denominator = int(bDen->ints[i]);
            if (!s.bars.empty() && b.start < s.bars.back().start - 1e-9) return error = tr("Bars are not in time order (bar %1).", (long long)i + 1), false;
            const bool newTime = s.times.empty() || s.times.back().numerator != b.numerator || s.times.back().denominator != b.denominator;
            if (newTime) s.times.push_back({b.start, b.number, b.numerator, b.denominator});
            if (bFifths) {
                const bool minor = bMode && bMode->txt[i] == "minor";
                if (s.keys.empty() || s.keys.back().fifths != bFifths->ints[i] || s.keys.back().minor != minor)
                    s.keys.push_back({b.start, b.number, int(bFifths->ints[i]), minor});
            }
            if (bTempo && (s.tempos.empty() || std::abs(s.tempos.back().bpm - bTempo->num[i]) > 1e-9))
                s.tempos.push_back({b.start, b.number, bTempo->num[i], bSec ? bSec->num[i] : 0});
            s.bars.push_back(b);
        }
    } else {
        if (warnings) warnings->push_back(tr("No Bars given (Read Music's Bars): bars made from the events' bar numbers, in 4/4."));
        int most = 0;
        for (const music::Event& e : s.events) most = std::max(most, e.bar);
        std::vector<double> starts(size_t(most), -1);
        for (const music::Event& e : s.events)
            if (starts[size_t(e.bar) - 1] < 0) starts[size_t(e.bar) - 1] = e.start - e.beat;
        double end = 0;
        for (const music::Event& e : s.events) end = std::max(end, e.start + e.duration);
        for (int i = 0; i < most; ++i) {
            music::Bar b;
            b.number = i + 1;
            b.label = std::to_string(i + 1);
            b.start = starts[size_t(i)] >= 0 ? starts[size_t(i)] : (i ? s.bars.back().start + s.bars.back().length : 0);
            s.bars.push_back(b);
        }
        for (size_t i = 0; i < s.bars.size(); ++i)
            s.bars[i].length = std::max(1e-6, (i + 1 < s.bars.size() ? s.bars[i + 1].start : std::max(end, s.bars[i].start + 4)) - s.bars[i].start);
        s.times.push_back({0, 1, 4, 4});
    }
    for (const music::Event& e : s.events)
        if (size_t(e.bar) > s.bars.size()) return error = tr("An event is in bar %1 but Bars has %2.", (long long)e.bar, (long long)s.bars.size()), false;
    s.length = s.bars.empty() ? 0 : s.bars.back().start + s.bars.back().length;
    s.format = "Read Music events";
    for (const music::Event& e : s.events) s.lengthSeconds = std::max(s.lengthSeconds, e.seconds + e.secondsLength);
    return true;
}

std::vector<Port> scoreInputs() { return {in("Events", Type::Geometry), maybe(in("Bars", Type::Geometry))}; }

Port listOut(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

// ---- music.bars
NodeKind barsKind()
{
    NodeKind k = kind("music.bars", "Bars and Beats", "Music");
    k.inputs = scoreInputs();
    k.outputs = {out("Bars", Type::Geometry), listOut("Notes", Type::Integer), listOut("Density", Type::Number), listOut("Strong", Type::Text),
                 listOut("Chords", Type::Text), out("Accents", Type::Geometry), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        const auto chords = music::chordsOf(s);
        const auto bars = music::barsOf(s, chords);
        const size_t n = bars.size();
        std::vector<ON_3dPoint> pts;
        auto number = makeColumn("number", Domain::Point, AType::Integer, n);
        auto start = makeColumn("start", Domain::Point, AType::Number, n);
        auto length = makeColumn("length", Domain::Point, AType::Number, n);
        auto notes = makeColumn("notes", Domain::Point, AType::Integer, n);
        auto onsets = makeColumn("onsets", Domain::Point, AType::Integer, n);
        auto density = makeColumn("density", Domain::Point, AType::Number, n);
        auto meter = makeColumn("meter", Domain::Point, AType::Text, n);
        auto beats = makeColumn("big_beats", Domain::Point, AType::Integer, n);
        auto strong = makeColumn("strong", Domain::Point, AType::Text, n);
        auto chordCol = makeColumn("chords", Domain::Point, AType::Text, n);
        for (size_t i = 0; i < n; ++i) {
            const music::BarInfo& b = bars[i];
            pts.emplace_back(b.start, 0, 0);
            number->ints[i] = b.bar, start->num[i] = b.start, length->num[i] = b.length;
            notes->ints[i] = b.notes, onsets->ints[i] = b.onsets, density->num[i] = b.density;
            meter->txt[i] = std::to_string(b.meter.numerator) + "/" + std::to_string(b.meter.denominator);
            beats->ints[i] = (long long)b.meter.groups.size();
            std::string st, ch;
            for (double x : b.strong) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%s%g", st.empty() ? "" : " ", x);
                st += buf;
            }
            for (const auto& c : b.chords) ch += (ch.empty() ? "" : " ") + c;
            strong->txt[i] = st, chordCol->txt[i] = ch;
            a.out[1].push_back(Value::integer(b.notes));
            a.out[2].push_back(Value::number(b.density));
            a.out[3].push_back(Value::text(st));
            a.out[4].push_back(Value::text(ch));
        }
        auto attrs = std::make_shared<Attributes>();
        attrs->columns = {number, start, length, notes, onsets, density, meter, beats, strong, chordCol};
        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs)));
        // Every event with its big beat (1 ...) and accent (3 strong, 2 medium, 1 weak big beat, 0 between).
        const Value* gv = &a.in[0][0];
        const auto* g = gv->asGeometry();
        const AttrPtr have = attributesOf(*g);
        const Column* cBar = have->find("bar");
        const Column* cBeat = have->find("beat");
        const size_t m = cBar->size();
        auto big = makeColumn("big_beat", Domain::Point, AType::Integer, m);
        auto accent = makeColumn("accent", Domain::Point, AType::Integer, m);
        for (size_t i = 0; i < m; ++i) {
            const size_t bi = size_t(std::max<long long>(1, cBar->ints[i])) - 1;
            if (bi >= s.bars.size()) continue;
            const music::Meter mt = music::meterOf(s.bars[bi].numerator, s.bars[bi].denominator);
            const double at = cBeat ? cBeat->num[i] : 0;
            big->ints[i] = music::bigBeatAt(mt, at, s.bars[bi].length);
            accent->ints[i] = music::accentAt(mt, at, s.bars[bi].length);
        }
        a.out[5].push_back(Value::geometry(withAttributes(bareGeometry(*g), have->with(big)->with(accent))));
        std::string report;
        std::vector<std::string> seen;
        for (const auto& t : s.times) {
            const std::string line = music::meterText(music::meterOf(t.numerator, t.denominator));
            if (std::find(seen.begin(), seen.end(), line) == seen.end()) seen.push_back(line), report += (report.empty() ? "" : " | ") + line;
        }
        int total = 0;
        for (const auto& b : bars) total += b.notes;
        report += "; " + std::to_string(n) + " bars, " + std::to_string(total) + " notes";
        a.out[6].push_back(Value::text(report));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Per bar of a score: notes, density (notes a beat), the strong beats of its time signature (6/8 two big beats, 3/4 three) and the chords starting in it; and every event's big beat and accent"));
    return k;
}

// ---- music.phrases
NodeKind phrasesKind()
{
    NodeKind k = kind("music.phrases", "Phrases", "Music");
    k.inputs = scoreInputs();
    k.inputs.push_back(in("Min Bars", Type::Number, num(2)));
    k.outputs = {out("Phrases", Type::Geometry), listOut("Start", Type::Number), listOut("End", Type::Number), listOut("Ending", Type::Text),
                 out("Count", Type::Integer), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        const double minBars = a.in[2].empty() ? 2 : number(a.in[2]);
        if (!std::isfinite(minBars) || minBars < 0 || minBars > 1000) return error = tr("Min Bars is 0 to 1000."), false;
        const auto phrases = music::phrasesOf(s, music::chordsOf(s), minBars);
        const size_t n = phrases.size();
        std::vector<ON_3dPoint> pts;
        auto start = makeColumn("start", Domain::Point, AType::Number, n);
        auto end = makeColumn("end", Domain::Point, AType::Number, n);
        auto from = makeColumn("bar_from", Domain::Point, AType::Integer, n);
        auto to = makeColumn("bar_to", Domain::Point, AType::Integer, n);
        auto ending = makeColumn("ending", Domain::Point, AType::Text, n);
        std::string report = std::to_string(n) + (n == 1 ? " phrase" : " phrases");
        for (size_t i = 0; i < n; ++i) {
            const music::Phrase& p = phrases[i];
            pts.emplace_back(p.start, 0, 0);
            start->num[i] = p.start, end->num[i] = p.end, from->ints[i] = p.barFrom, to->ints[i] = p.barTo, ending->txt[i] = p.ending;
            a.out[1].push_back(Value::number(p.start));
            a.out[2].push_back(Value::number(p.end));
            a.out[3].push_back(Value::text(p.ending));
            report += (i ? "; " : ": ") + std::string("bars ") + std::to_string(p.barFrom) + "-" + std::to_string(p.barTo) + " (" + p.ending + ")";
        }
        auto attrs = std::make_shared<Attributes>();
        attrs->columns = {start, end, from, to, ending};
        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs)));
        a.out[4].push_back(Value::integer((long long)n));
        a.out[5].push_back(Value::text(report));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A score cut into phrases at silences, rests of a big beat in the melody, cadences (V-I, IV-I) and long notes, strongest first, none shorter than Min Bars"));
    return k;
}

// ---- music.motifs
NodeKind motifsKind()
{
    NodeKind k = kind("music.motifs", "Motifs", "Music");
    k.inputs = scoreInputs();
    k.inputs.push_back(in("Min Notes", Type::Integer, integer(4)));
    k.inputs.push_back(in("Max Notes", Type::Integer, integer(8)));
    k.inputs.push_back(in("Most", Type::Integer, integer(8)));
    k.outputs = {listOut("Marks", Type::Geometry), listOut("Motif", Type::Integer), listOut("Relation", Type::Text), listOut("Start", Type::Number),
                 out("Count", Type::Integer), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        music::MotifOptions o;
        o.minNotes = int(a.in[2].empty() ? 4 : integerOf(a.in[2]));
        o.maxNotes = int(a.in[3].empty() ? 8 : integerOf(a.in[3]));
        o.most = int(a.in[4].empty() ? 8 : integerOf(a.in[4]));
        if (o.minNotes < 2 || o.minNotes > 32 || o.maxNotes < o.minNotes || o.maxNotes > 32)
            return error = tr("Min Notes is 2 to 32 and Max Notes from Min Notes to 32."), false;
        if (o.most < 1 || o.most > 64) return error = tr("Most is 1 to 64."), false;
        const auto motifs = music::motifsOf(s, o);
        std::string report = std::to_string(motifs.size()) + (motifs.size() == 1 ? " motif" : " motifs");
        for (const music::Motif& m : motifs) {
            report += "\n" + music::motifText(s, m);
            for (size_t i = 0; i < m.occurrences.size(); ++i) {
                const music::MotifOccurrence& occ = m.occurrences[i];
                std::vector<ON_3dPoint> pts;
                for (int e : occ.events) pts.emplace_back(s.events[size_t(e)].start, double(s.events[size_t(e)].pitch), 0);
                // A mark: the statement drawn through its notes (x = start in beats, y = pitch), its motif and relation on it.
                const Value id = Value::integer(m.id), rel = Value::text(occ.relation()), idx = Value::integer((long long)i + 1);
                const Value tp = Value::integer(occ.transpose), sc = Value::number(occ.scale);
                auto attrs = std::make_shared<Attributes>();
                // Card 64D: start and length (beats) and factor (= scale) too, so Motif Transforms (music.map_motif) reads the marks as
                // they are.
                const Value st = Value::number(occ.start), len = Value::number(occ.end - occ.start), bar = Value::integer(occ.bar);
                const Value part = Value::integer(occ.part), voice = Value::integer(occ.voice);
                attrs->columns = {makeColumn("motif", Domain::Detail, AType::Integer, 1, &id), makeColumn("relation", Domain::Detail, AType::Text, 1, &rel),
                                  makeColumn("statement", Domain::Detail, AType::Integer, 1, &idx), makeColumn("transpose", Domain::Detail, AType::Integer, 1, &tp),
                                  makeColumn("scale", Domain::Detail, AType::Number, 1, &sc), makeColumn("start", Domain::Detail, AType::Number, 1, &st),
                                  makeColumn("length", Domain::Detail, AType::Number, 1, &len), makeColumn("factor", Domain::Detail, AType::Number, 1, &sc),
                                  makeColumn("bar", Domain::Detail, AType::Integer, 1, &bar), makeColumn("part", Domain::Detail, AType::Integer, 1, &part),
                                  makeColumn("voice", Domain::Detail, AType::Integer, 1, &voice)};
                a.out[0].push_back(Value::geometry(withAttributes(polylineOf(pts), attrs)));
                a.out[1].push_back(Value::integer(m.id));
                a.out[2].push_back(Value::text(occ.relation()));
                a.out[3].push_back(Value::number(occ.start));
            }
        }
        a.out[4].push_back(Value::integer((long long)motifs.size()));
        a.out[5].push_back(Value::text(report));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Recurring interval-and-rhythm patterns of a score, each statement named against the theme: repeat, transposition, inversion, retrograde, retrograde inversion, augmentation, diminution or free variant; a polyline mark per statement"));
    return k;
}

// ---- music.intervals
NodeKind intervalsKind()
{
    NodeKind k = kind("music.intervals", "Interval Ratios", "Music");
    k.inputs = {in("Events", Type::Geometry), in("Kind", Type::Text, text("both"))};
    k.outputs = {listOut("Interval", Type::Text), listOut("Ratio", Type::Text), listOut("Value", Type::Number), listOut("Count", Type::Integer),
                 listOut("Share", Type::Number), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;  // bars are not needed here
        if (!scoreOf(a.in[0], Data{}, nullptr, s, error)) return false;
        std::string which = words(a.in[1]);
        std::transform(which.begin(), which.end(), which.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (which.empty()) which = "both";
        if (which != "both" && which != "melodic" && which != "harmonic") return error = tr("Kind is melodic, harmonic or both."), false;
        const music::IntervalStats st = music::intervalsOf(s);
        int total = 0;
        std::vector<int> counts(13, 0);
        for (int i = 0; i <= 12; ++i) {
            if (which != "harmonic") counts[size_t(i)] += st.melodic[size_t(i)].count;
            if (which != "melodic") counts[size_t(i)] += st.harmonic[size_t(i)].count;
            total += counts[size_t(i)];
        }
        std::string report = std::to_string(total) + " intervals (" + which + ")";
        for (int i = 0; i <= 12; ++i) {
            a.out[0].push_back(Value::text(music::intervalName(i)));
            a.out[1].push_back(Value::text(music::intervalRatio(i)));
            a.out[2].push_back(Value::number(music::intervalRatioValue(i)));
            a.out[3].push_back(Value::integer(counts[size_t(i)]));
            a.out[4].push_back(Value::number(total ? double(counts[size_t(i)]) / total : 0));
            if (counts[size_t(i)]) report += std::string(", ") + music::intervalName(i) + " " + music::intervalRatio(i) + " x" + std::to_string(counts[size_t(i)]);
        }
        a.out[5].push_back(Value::text(report));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "How often each interval occurs in a score (melodic: consecutive notes of a line; harmonic: notes starting together), with its just frequency ratio: octave 2:1, fifth 3:2, fourth 4:3 ..."));
    return k;
}

// ---- music.density
NodeKind densityKind()
{
    NodeKind k = kind("music.density", "Density", "Music");
    k.inputs = scoreInputs();
    k.inputs.push_back(in("Step", Type::Number, num(0)));
    k.inputs.push_back(in("Height", Type::Number, num(1)));
    k.outputs = {out("Curve", Type::Geometry), listOut("Density", Type::Number), listOut("Range", Type::Integer), listOut("Velocity", Type::Number),
                 listOut("Start", Type::Number), out("Peak", Type::Integer), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        const double step = a.in[2].empty() ? 0 : number(a.in[2]);
        const double height = a.in[3].empty() ? 1 : number(a.in[3]);
        if (!std::isfinite(step) || step < 0) return error = tr("Step is 0 (per bar) or a length in beats."), false;
        if (!finite(height, error)) return false;
        const auto w = music::densityOf(s, step);
        if (w.empty()) return error = tr("The score has no bars."), false;
        std::vector<ON_3dPoint> pts;
        auto attrsCurve = std::make_shared<Attributes>();
        for (const auto& d : w) {
            pts.emplace_back((d.start + d.end) / 2, d.density * height, 0);
            a.out[1].push_back(Value::number(d.density));
            a.out[2].push_back(Value::integer(d.range()));
            a.out[3].push_back(Value::number(d.velocity));
            a.out[4].push_back(Value::number(d.start));
        }
        const int peak = music::densityPeak(w);
        const Value pk = Value::integer(peak + 1);
        attrsCurve->columns = {makeColumn("peak", Domain::Detail, AType::Integer, 1, &pk)};
        // The curve: x the middle of each bar (or step) in beats, y its notes a beat times Height.
        a.out[0].push_back(Value::geometry(withAttributes(polylineOf(pts), attrsCurve)));
        a.out[5].push_back(Value::integer(step > 0 ? peak + 1 : w[size_t(peak)].bar));
        char buf[200];
        std::snprintf(buf, sizeof buf, "%zu %s; peak %s %d: %.3g notes a beat (range %d, velocity %.0f)", w.size(), step > 0 ? "steps" : "bars",
                      step > 0 ? "step" : "bar", step > 0 ? peak + 1 : w[size_t(peak)].bar, w[size_t(peak)].density, w[size_t(peak)].range(), w[size_t(peak)].velocity);
        a.out[6].push_back(Value::text(buf));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Per bar (or per Step beats) of a score: notes a beat, pitch range and mean velocity; the density as a polyline (x beats, y density x Height) and where it peaks"));
    return k;
}

// ---- music.form
NodeKind formKind()
{
    NodeKind k = kind("music.form", "Form", "Music");
    k.inputs = scoreInputs();
    k.inputs.push_back(in("Similarity", Type::Number, num(0.75)));
    k.inputs.push_back(in("Min Bars", Type::Integer, integer(2)));
    k.outputs = {out("Sections", Type::Geometry), listOut("Label", Type::Text), listOut("Bar Labels", Type::Text), out("Kind", Type::Text),
                 listOut("Entries", Type::Text), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        const double sim = a.in[2].empty() ? 0.75 : number(a.in[2]);
        const long long minRun = a.in[3].empty() ? 2 : integerOf(a.in[3]);
        if (!(sim > 0 && sim <= 1)) return error = tr("Similarity is more than 0 and at most 1."), false;
        if (minRun < 1 || minRun > 1000) return error = tr("Min Bars is 1 to 1000."), false;
        const music::Form f = music::formOf(s, music::phrasesOf(s, music::chordsOf(s)), sim, int(minRun));
        const size_t n = f.sections.size();
        std::vector<ON_3dPoint> pts;
        auto label = makeColumn("label", Domain::Point, AType::Text, n);
        auto from = makeColumn("bar_from", Domain::Point, AType::Integer, n);
        auto to = makeColumn("bar_to", Domain::Point, AType::Integer, n);
        auto start = makeColumn("start", Domain::Point, AType::Number, n);
        auto end = makeColumn("end", Domain::Point, AType::Number, n);
        auto ret = makeColumn("returns", Domain::Point, AType::Text, n);
        auto intensity = makeColumn("intensity", Domain::Point, AType::Number, n);  // 2026-12-23: Form to Sequence sizes by it
        for (size_t i = 0; i < n; ++i) {
            const music::Section& sec = f.sections[i];
            pts.emplace_back(sec.start, 0, 0);
            label->txt[i] = sec.label, from->ints[i] = sec.barFrom, to->ints[i] = sec.barTo, start->num[i] = sec.start, end->num[i] = sec.end;
            ret->txt[i] = sec.returnOf >= 0 ? f.sections[size_t(sec.returnOf)].label : std::string();
            intensity->num[i] = sec.intensity;
            a.out[1].push_back(Value::text(sec.label));
        }
        auto attrs = std::make_shared<Attributes>();
        attrs->columns = {label, from, to, start, end, ret, intensity};
        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs)));
        for (const auto& l : f.barLabels) a.out[2].push_back(Value::text(l));
        a.out[3].push_back(Value::text(f.kind));
        for (const auto& e : f.entries)
            a.out[4].push_back(Value::text("part " + std::to_string(e.part) + " voice " + std::to_string(e.voice) + " bar " + std::to_string(e.bar) + " " +
                                           (e.transpose >= 0 ? "+" : "") + std::to_string(e.transpose) + (e.tonal ? " tonal" : "")));
        std::string report = f.kind + ": " + f.letters;
        for (const auto& note : f.notes) report += "; " + note;
        if (!f.climax.empty()) report += "; " + f.climax;
        a.out[5].push_back(Value::text(report));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A score's sections (A, B, A' ...) by where its material comes back, bar by bar; the form named (ternary ABA, rondo, binary, strophic, through-composed) and a fugue's subject entries"));
    return k;
}

// ---- music.summary
NodeKind summaryKind()
{
    NodeKind k = kind("music.summary", "Structure Summary", "Music");
    k.inputs = scoreInputs();
    k.outputs = {out("Summary", Type::Text), out("JSON", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        music::Score s;
        if (!scoreOf(a.in[0], a.in[1], &a.warnings, s, error)) return false;
        const music::Structure st = music::analyse(s);
        a.out[0].push_back(Value::text(music::structureText(s, st)));
        a.out[1].push_back(Value::text(music::structureJson(s, st, "summary")));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A score's structure in one text (and JSON): metre, bars, harmony, phrases, motifs, interval ratios, density and form, as MCP's read_music op=summary gives it"));
    return k;
}

[[maybe_unused]] const bool kMusicAnalysisKindsAdded = addKindSource([] {
    return std::vector<NodeKind>{barsKind(), phrasesKind(), motifsKind(), intervalsKind(), densityKind(), formKind(), summaryKind()};
});

}  // namespace

}  // namespace dn::nodes::kindlib

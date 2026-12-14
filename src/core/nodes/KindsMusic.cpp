// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): the music nodes (category Music).
//   music.read    Read Music: a score (a .mid, .musicxml, .xml or .mxl file, or one ReadMusic kept in the model, by name)
//                 as a point cloud with one point per event, the event table on its points as attributes (card 43A):
//                 start, duration, pitch, velocity, part, voice, bar, beat, seconds, seconds_length, part_name, the group
//                 rest; and its bars as a second point cloud (number, label, start, length, numerator, denominator,
//                 tempo, key_fifths, key_mode, seconds).
//   music.events  Music Events: the events kept by part, voice, bar range and pitch range, their attributes with them.
// The points are only a handle: x the start in beats, y the pitch (a rest 0, a bar 0), z 0; card 64C maps them to space.
#include <algorithm>
#include <cmath>

#include "core/Music.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

[[maybe_unused]] const char* const kMusicWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Music"),     QT_TRANSLATE_NOOP("DNURBS", "Read Music"), QT_TRANSLATE_NOOP("DNURBS", "Music Events"),
    QT_TRANSLATE_NOOP("DNURBS", "Events"),    QT_TRANSLATE_NOOP("DNURBS", "Rests"),      QT_TRANSLATE_NOOP("DNURBS", "Voice"),
    QT_TRANSLATE_NOOP("DNURBS", "Bar From"),  QT_TRANSLATE_NOOP("DNURBS", "Bar To"),     QT_TRANSLATE_NOOP("DNURBS", "Pitch Min"),
    QT_TRANSLATE_NOOP("DNURBS", "Pitch Max"), QT_TRANSLATE_NOOP("DNURBS", "Duration")};

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    s.erase(0, a);
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::unique_ptr<ON_PointCloud> cloudOf(const std::vector<ON_3dPoint>& pts)
{
    auto cloud = std::make_unique<ON_PointCloud>();
    cloud->m_P.Reserve(int(pts.size()));
    for (const ON_3dPoint& p : pts) cloud->m_P.Append(p);
    cloud->BoundingBox();
    return cloud;
}

// The events (rests too when `rests`) as a point cloud carrying the event table.
Value eventsValue(const music::Score& s, bool rests)
{
    std::vector<const music::Event*> list;
    for (const music::Event& e : s.events)
        if (rests || !e.rest()) list.push_back(&e);
    const size_t n = list.size();
    std::vector<ON_3dPoint> pts;
    pts.reserve(n);
    auto start = makeColumn("start", Domain::Point, AType::Number, n);
    auto duration = makeColumn("duration", Domain::Point, AType::Number, n);
    auto pitch = makeColumn("pitch", Domain::Point, AType::Integer, n);
    auto velocity = makeColumn("velocity", Domain::Point, AType::Integer, n);
    auto part = makeColumn("part", Domain::Point, AType::Integer, n);
    auto voice = makeColumn("voice", Domain::Point, AType::Integer, n);
    auto bar = makeColumn("bar", Domain::Point, AType::Integer, n);
    auto beat = makeColumn("beat", Domain::Point, AType::Number, n);
    auto seconds = makeColumn("seconds", Domain::Point, AType::Number, n);
    auto secondsLength = makeColumn("seconds_length", Domain::Point, AType::Number, n);
    auto partName = makeColumn("part_name", Domain::Point, AType::Text, n);
    auto rest = makeColumn("rest", Domain::Point, AType::Flag, n);
    for (size_t i = 0; i < n; ++i) {
        const music::Event& e = *list[i];
        pts.emplace_back(e.start, e.rest() ? 0.0 : double(e.pitch), 0.0);
        start->num[i] = e.start;
        duration->num[i] = e.duration;
        pitch->ints[i] = e.pitch;
        velocity->ints[i] = e.velocity;
        part->ints[i] = e.part;
        voice->ints[i] = e.voice;
        bar->ints[i] = e.bar;
        beat->num[i] = e.beat;
        seconds->num[i] = e.seconds;
        secondsLength->num[i] = e.secondsLength;
        partName->txt[i] = e.part >= 1 && size_t(e.part) <= s.parts.size() ? s.parts[size_t(e.part) - 1].name : std::string();
        rest->flag[i] = e.rest() ? 1 : 0;
    }
    auto attrs = std::make_shared<Attributes>();
    attrs->columns = {start, duration, pitch, velocity, part, voice, bar, beat, seconds, secondsLength, partName, rest};
    // The whole: which score, how long.
    const Value name = Value::text(s.name), length = Value::number(s.length), bars = Value::integer((long long)s.bars.size());
    attrs->columns.push_back(makeColumn("score", Domain::Detail, AType::Text, 1, &name));
    attrs->columns.push_back(makeColumn("length", Domain::Detail, AType::Number, 1, &length));
    attrs->columns.push_back(makeColumn("bars", Domain::Detail, AType::Integer, 1, &bars));
    return Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs));
}

// The bar table, with what is in force at each bar's start (time signature, tempo, key).
Value barsValue(const music::Score& s)
{
    const size_t n = s.bars.size();
    std::vector<ON_3dPoint> pts;
    auto number = makeColumn("number", Domain::Point, AType::Integer, n);
    auto label = makeColumn("label", Domain::Point, AType::Text, n);
    auto start = makeColumn("start", Domain::Point, AType::Number, n);
    auto length = makeColumn("length", Domain::Point, AType::Number, n);
    auto numerator = makeColumn("numerator", Domain::Point, AType::Integer, n);
    auto denominator = makeColumn("denominator", Domain::Point, AType::Integer, n);
    auto tempo = makeColumn("tempo", Domain::Point, AType::Number, n);
    auto fifths = makeColumn("key_fifths", Domain::Point, AType::Integer, n);
    auto mode = makeColumn("key_mode", Domain::Point, AType::Text, n);
    auto seconds = makeColumn("seconds", Domain::Point, AType::Number, n);
    for (size_t i = 0; i < n; ++i) {
        const music::Bar& b = s.bars[i];
        pts.emplace_back(b.start, 0, 0);
        number->ints[i] = b.number;
        label->txt[i] = b.label;
        start->num[i] = b.start;
        length->num[i] = b.length;
        numerator->ints[i] = b.numerator;
        denominator->ints[i] = b.denominator;
        double bpm = 120, sec = 0;
        for (const music::TempoChange& t : s.tempos)
            if (t.start <= b.start + 1e-7) bpm = t.bpm, sec = t.seconds + (b.start - t.start) * 60.0 / t.bpm;
        tempo->num[i] = bpm;
        seconds->num[i] = sec;
        int f = 0;
        bool minor = false;
        for (const music::KeyChange& k : s.keys)
            if (k.start <= b.start + 1e-7) f = k.fifths, minor = k.minor;
        fifths->ints[i] = f;
        mode->txt[i] = minor ? "minor" : "major";
    }
    auto attrs = std::make_shared<Attributes>();
    attrs->columns = {number, label, start, length, numerator, denominator, tempo, fifths, mode, seconds};
    return Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs));
}

NodeKind readKind()
{
    NodeKind k = kind("music.read", "Read Music", "Music");
    k.inputs = {in("File", Type::Text, text("")), in("Name", Type::Text, text("")), in("Rests", Type::Boolean, boolean(true))};
    k.outputs = {out("Events", Type::Geometry), out("Bars", Type::Geometry), out("Count", Type::Integer), out("Report", Type::Text)};
    k.readsModel = true;  // a score kept in the model, by name
    k.mainThread = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::string file = trimmed(words(a.in[0])), name = trimmed(words(a.in[1]));
        music::Score s;
        if (!file.empty()) {
            std::string why;
            if (!music::readMusicFile(file, s, why)) return error = why, false;
        } else if (!name.empty()) {
            if (!a.ctx.model || !music::findScore(*a.ctx.model, name, s)) {
                std::string names;
                if (a.ctx.model)
                    for (const std::string& n : music::scoreNames(*a.ctx.model)) names += (names.empty() ? "" : ", ") + n;
                return error = names.empty() ? tr("No score \"%1\" in the model (ReadMusic reads one in).", name)
                                             : tr("No score \"%1\" in the model; it has: %2.", name, names),
                       false;
            }
        } else {
            return error = tr("Give File (a .mid, .musicxml, .xml or .mxl) or Name (a score ReadMusic kept in the model)."), false;
        }
        const bool rests = a.in[2].empty() || yes(a.in[2]);
        a.out[0].push_back(eventsValue(s, rests));
        a.out[1].push_back(barsValue(s));
        a.out[2].push_back(Value::integer(rests ? (long long)s.events.size() : (long long)s.noteCount()));
        a.out[3].push_back(Value::text(music::summary(s)));
        for (const std::string& n : s.notes) a.warnings.push_back(n);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A score (a MIDI or MusicXML file, or one ReadMusic kept in the model) as a point cloud whose points carry the event table: start, duration, pitch, velocity, part, voice, bar, beat, seconds, the group rest; and its bars"));
    return k;
}

NodeKind eventsKind()
{
    NodeKind k = kind("music.events", "Music Events", "Music");
    k.inputs = {in("Events", Type::Geometry), in("Part", Type::Text, text("")), in("Voice", Type::Integer, integer(0)),
                in("Bar From", Type::Integer, integer(0)), in("Bar To", Type::Integer, integer(0)), in("Pitch Min", Type::Integer, integer(-1)),
                in("Pitch Max", Type::Integer, integer(-1)), in("Rests", Type::Boolean, boolean(true))};
    Port start = out("Start", Type::Number), duration = out("Duration", Type::Number), pitch = out("Pitch", Type::Integer);
    start.list = duration.list = pitch.list = true;
    k.outputs = {out("Events", Type::Geometry), out("Count", Type::Integer), start, duration, pitch};
    k.run = [](RunArgs& a, std::string& error) {
        const Value* gv = a.in[0].empty() ? nullptr : &a.in[0][0];
        const auto* g = gv ? gv->asGeometry() : nullptr;
        const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
        const Column* cStart = have ? have->find("start") : nullptr;
        const Column* cPitch = have ? have->find("pitch") : nullptr;
        const Column* cPart = have ? have->find("part") : nullptr;
        const Column* cVoice = have ? have->find("voice") : nullptr;
        const Column* cBar = have ? have->find("bar") : nullptr;
        const Column* cRest = have ? have->find("rest") : nullptr;
        const Column* cDur = have ? have->find("duration") : nullptr;
        const Column* cPartName = have ? have->find("part_name") : nullptr;
        const auto* cloud = g && *g ? ON_PointCloud::Cast(bareGeometry(*g).get()) : nullptr;
        if (!cloud || !cStart || !cPitch || !cPart || !cVoice || !cBar || !cDur)
            return error = tr("Events takes Read Music's Events (a point cloud carrying start, duration, pitch, part, voice and bar)."), false;
        const size_t n = size_t(cloud->m_P.Count());
        const std::string partWord = trimmed(words(a.in[1]));
        long long partNo = 0;
        if (!partWord.empty()) {
            char* e = nullptr;
            const long v = std::strtol(partWord.c_str(), &e, 10);
            if (e && *e == 0) partNo = v;
        }
        const long long voice = a.in[2].empty() ? 0 : integerOf(a.in[2]);
        const long long barFrom = a.in[3].empty() ? 0 : integerOf(a.in[3]), barTo = a.in[4].empty() ? 0 : integerOf(a.in[4]);
        const long long pMin = a.in[5].empty() ? -1 : integerOf(a.in[5]), pMax = a.in[6].empty() ? -1 : integerOf(a.in[6]);
        const bool rests = a.in[7].empty() || yes(a.in[7]);
        const bool pitchRange = pMin >= 0 || pMax >= 0;
        if (barFrom > 0 && barTo > 0 && barTo < barFrom) return error = tr("Bar To (%1) comes before Bar From (%2).", barTo, barFrom), false;
        bool partKnown = partWord.empty();
        std::vector<size_t> keep;
        for (size_t i = 0; i < n && i < cStart->size(); ++i) {
            const bool isRest = cRest ? cRest->flag[i] != 0 : cPitch->ints[i] < 0;
            if (!partWord.empty()) {
                const bool match = partNo ? cPart->ints[i] == partNo : (cPartName && cPartName->txt[i] == partWord);
                if (!match) continue;
                partKnown = true;
            }
            if (voice > 0 && cVoice->ints[i] != voice) continue;
            if (barFrom > 0 && cBar->ints[i] < barFrom) continue;
            if (barTo > 0 && cBar->ints[i] > barTo) continue;
            if (isRest) {
                if (!rests || pitchRange) continue;
            } else {
                if (pMin >= 0 && cPitch->ints[i] < pMin) continue;
                if (pMax >= 0 && cPitch->ints[i] > pMax) continue;
            }
            keep.push_back(i);
        }
        if (!partKnown) a.warnings.push_back(tr("No part \"%1\" (a part's number, or its name as part_name gives it).", partWord));
        std::vector<ON_3dPoint> pts;
        pts.reserve(keep.size());
        for (size_t i : keep) pts.push_back(cloud->m_P[int(i)]);
        auto attrs = std::make_shared<Attributes>();
        for (const ColumnPtr& c : have->columns) {
            if (c->domain != Domain::Point) {
                attrs->columns.push_back(c);
                continue;
            }
            auto col = makeColumn(c->name, Domain::Point, c->type, keep.size());
            for (size_t j = 0; j < keep.size(); ++j) col->copyFrom(j, *c, keep[j]);
            attrs->columns.push_back(col);
        }
        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloudOf(pts).release()), attrs)));
        a.out[1].push_back(Value::integer((long long)keep.size()));
        for (size_t i : keep) {
            a.out[2].push_back(Value::number(cStart->num[i]));
            a.out[3].push_back(Value::number(cDur->num[i]));
            a.out[4].push_back(Value::integer(cPitch->ints[i]));
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Read Music's events kept by part, voice, bar range and pitch range (a pitch range leaves rests out), with their attributes; also their starts, durations and pitches as lists"));
    return k;
}

[[maybe_unused]] const bool kMusicKindsAdded = addKindSource([] { return std::vector<NodeKind>{readKind(), eventsKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib

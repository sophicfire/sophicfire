// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A: MCP's read_music (McpMusic.h).
#include "McpMusic.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::music {

const char* const kInstructions =
    "\n\nMusic (card 64A): read_music op=read path=\"/abs/score.musicxml\" [name=] reads a MIDI (.mid), MusicXML (.musicxml, .xml) "
    "or compressed .mxl score into the model as data (not geometry; saved with the model), and says what it holds: parts, bars, "
    "notes, rests, time signatures, keys, tempi. Reading a file needs Full permission (a headless Sophicfire: only in its --files "
    "folders). op=events name= gives the event table (start and duration in beats, a quarter note = 1; pitch as a MIDI number, "
    "-1 a rest; velocity; part; voice; bar; beat in the bar; seconds), filtered by part=, voice=, bars=[from,to], pitch=[lo,hi], "
    "rests=false; offset= and count= page it. The Read Music node (Name=) gives the same table as point attributes. "
    "op=summary name= (card 64B) gives the score's structure in words and JSON: metre and strong beats, chords and harmonic "
    "rhythm, phrases, motifs and their variants (inversion, retrograde, augmentation ...), interval ratios (3:2 ...), where the "
    "density peaks, and the form (sections A B A' in bars and beats, ternary, rondo, fugue entries), then each section's intensity "
    "(0 to 1) and role in a spatial sequence (entrance, development, climax, return; no climax when no section stands above the "
    "opening), which music.map_* node takes what (card 64D), and \"start\": a nodes call that runs as it is and puts the form in "
    "space as one mass a section (2026-12-23); op=motifs and "
    "op=form give those in full (op=form's sections JSON goes into music.map_form's Sections as it is). "
    "Use the score's structure, not its notes one by one: relations first, then masses, details, commands.";

const char* const kExampleArguments = "{\"op\": \"events\", \"name\": \"bwv846\", \"bars\": [1, 2], \"part\": 1}";
const char* const kExampleNote =
    "The events of part 1 in bars 1 and 2 of the score kept as bwv846 (read_music op=read path= reads one in): one row per note "
    "or rest, with its start and length in beats and seconds, pitch, bar and beat.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QJsonObject numbers(const char* d)
{
    return {{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QString::fromLatin1(d)}};
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "read_music"},
            {"description",
             QStringLiteral("Scores as data (card 64A). op=read path=\"/abs/file\" [name=] reads a MIDI (.mid), MusicXML (.musicxml, .xml) or "
                            ".mxl file into the model (kept by name, default the file's; saved in the 3dm; one undo step; Full permission, "
                            "a headless Sophicfire only in its --files folders); op=read name= alone says what a kept score holds. op=events "
                            "name= [part= (number or name)] [voice=] [bars=[from,to]] [pitch=[lo,hi]] [rests=false] [offset=0] [count=200] "
                            "gives the event table: start, duration (beats, a quarter = 1), pitch (MIDI number, -1 a rest), velocity, part, "
                            "voice, bar, beat in the bar, seconds, seconds long. op=summary name= gives the structure (card 64B): metre and "
                            "strong beats, chords and harmonic rhythm, phrases, motifs with their inversions / retrogrades / augmentations, "
                            "interval ratios, the density peak, the form (A B A', rondo, fugue entries), each section's intensity and role "
                            "(climax only when one stands out), and \"start\", a nodes call to run as it is: the form as one mass a section; "
                            "op=motifs every statement of each "
                            "motif; op=form the sections, bar labels and phrases. With one score kept, name may be left out. "
                            "MusicXML repeats are played out (repeats=written keeps the measures); p, mf, ff and hairpins become velocities. "
                            // Card 64E: scoring agents placed fins and boxes one by one, not knowing these nodes were there.
                            "Into space with nodes (nodes op=build; describe_node gives each; get_guide topic=music_space the method), "
                            "all reading the Read Music node (music.read Name=) and nothing counted by hand: music.map_density (note "
                            "density to the spacing of fins, mullions, louvres), music.map_bays (the metre to a column grid), "
                            "music.map_solid_void (rests or notes to openings in a wall), music.map_pitch (pitch to height), "
                            "music.map_form (the form to a spatial sequence), music.map_motif (a motif's variations to mirrored and "
                            "scaled copies of a shape), music.map_time (time along a line, circle, spiral or grid), music.map_voice, "
                            "music.map_velocity, music.map_ratio.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"read", "events", "summary", "motifs", "form"}}, {"description", "What to do (default read)."}}},
                                      {"path", prop("string", QStringLiteral("read: the score file's full path (.mid, .midi, .musicxml, .xml, .mxl)."))},
                                      {"name", prop("string", QStringLiteral("read: the name to keep it under (default the file's name); events, summary, motifs, form / read without path: the kept score."))},
                                      {"repeats", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"played", "written"}},
                                                   {"description", "read: MusicXML repeat signs and numbered endings played out, so time runs as the piece is heard (played, the default), or the measures as written."}}},
                                      {"part", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}},
                                                {"description", "events: one part, by number (1 ...) or name."}}},
                                      {"voice", prop("integer", QStringLiteral("events: one voice (1 ...)."))},
                                      {"bars", numbers("events: [from, to] bar numbers (1-based, both kept).")},
                                      {"pitch", numbers("events: [lowest, highest] MIDI numbers (leaves rests out).")},
                                      {"rests", prop("boolean", QStringLiteral("events: false leaves rests out (default true)."))},
                                      {"offset", prop("integer", QStringLiteral("events: the first row (default 0)."))},
                                      {"count", prop("integer", QStringLiteral("events: how many rows at most (default 200, at most 2000)."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"read_music") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("read"));
    // Card 64B: summary, motifs and form are the score's structure (core/MusicAnalysis.h), worked out by the window.
    if (op != u"read" && op != u"events" && op != u"summary" && op != u"motifs" && op != u"form")
        return textResult(QStringLiteral("read_music: op is read, events, summary, motifs or form."), true);
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("read_music");
    req["op"] = op;
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("read_music: ") + r.value(QStringLiteral("error")).toString(), true);
    QStringList out;
    if (r.contains(QStringLiteral("said"))) out << r.value(QStringLiteral("said")).toString();
    QJsonObject rest = r;
    rest.remove(QStringLiteral("ok"));
    rest.remove(QStringLiteral("said"));
    out << QString::fromUtf8(QJsonDocument(rest).toJson(QJsonDocument::Compact));
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::music

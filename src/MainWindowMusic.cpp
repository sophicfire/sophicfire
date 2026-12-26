// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): the window's side of MCP's read_music (cmd "read_music").
// - op=read path=: the score file read (core/Music.h) and kept in the model (DNURBS.Music) as one undo step marked [AI].
//   A file read: Full permission, run without asking as Import is; a headless Sophicfire reads only inside the folders
//   it was started with (--files, the --open file, its recovery folder).
// - op=read name= (no path): what a kept score holds. op=events: its event table, filtered and paged (Read Only).
// - op=summary, motifs, form (card 64B): its structure, core/MusicAnalysis.h (Read Only).
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "MainWindow.h"
#include "core/Music.h"
#include "core/MusicAnalysis.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

QJsonObject scoreJson(const dn::music::Score& s)
{
    QJsonArray parts, times, keys, tempos, notes;
    for (const auto& p : s.parts) parts.append(QJsonObject{{"id", q(p.id)}, {"name", q(p.name)}});
    for (const auto& t : s.times) times.append(QJsonObject{{"bar", t.bar}, {"start", t.start}, {"time", QStringLiteral("%1/%2").arg(t.numerator).arg(t.denominator)}});
    for (const auto& k : s.keys) keys.append(QJsonObject{{"bar", k.bar}, {"start", k.start}, {"key", q(dn::music::keyName(k.fifths, k.minor))}, {"fifths", k.fifths}});
    for (const auto& t : s.tempos) tempos.append(QJsonObject{{"bar", t.bar}, {"start", t.start}, {"bpm", t.bpm}, {"seconds", t.seconds}});
    for (const auto& n : s.notes) notes.append(q(n));
    QJsonObject o{{"name", q(s.name)},
                  {"source", q(s.source)},
                  {"format", q(s.format)},
                  {"parts", parts},
                  {"bars", int(s.bars.size())},
                  {"notes", s.noteCount()},
                  {"rests", s.restCount()},
                  {"times", times},
                  {"keys", keys},
                  {"tempos", tempos},
                  {"length_beats", s.length},
                  {"length_seconds", s.lengthSeconds}};
    if (!notes.isEmpty()) o["read_notes"] = notes;
    return o;
}

}  // namespace

std::optional<QJsonObject> MainWindow::mcpMusicGate(const QJsonObject& req, int tier)
{
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (req.value(QStringLiteral("op")).toString(QStringLiteral("read")) != u"read" || path.isEmpty()) return std::nullopt;  // reads the model only
    if (tier < 2)
        return fail(QStringLiteral("read_music op=read path= reads a file: Sophicfire gives this MCP client %1 permission; it needs Full (the user "
                                   "can change it in Sophicfire: Tools > MCP Permissions).")
                        .arg(tier == 0 ? QStringLiteral("Read Only") : QStringLiteral("Modeling")));
    if (!QDir::isAbsolutePath(path)) return fail(QStringLiteral("read_music: path is the score file's full path, not \"%1\".").arg(path));
    // Card 60D: headless, nobody to ask: only the folders it was started with.
    if (headless() && !headlessAllows(QStringLiteral("ReadMusic ") + path, path)) return fail(headlessRefusedText());
    return std::nullopt;
}

QJsonObject MainWindow::mcpMusicRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("read"));
    const std::string name = req.value(QStringLiteral("name")).toString().trimmed().toStdString();
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (op == u"read" && !path.isEmpty()) {
        dn::music::Score s;
        std::string why;
        // 2026-12-23: repeats are played out unless repeats="written".
        const QString repeats = req.value(QStringLiteral("repeats")).toString(QStringLiteral("played")).trimmed().toLower();
        if (repeats != u"played" && repeats != u"written") return fail(QStringLiteral("read_music: repeats is played (the default) or written."));
        dn::music::ReadOptions options;
        options.expandRepeats = repeats != u"written";
        if (!dn::music::readMusicFile(QDir::cleanPath(path).toStdString(), s, why, options)) return fail(q(why));
        if (!name.empty()) s.name = name;
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo("[AI] read_music");
        dn::music::keepScore(m_doc, s, "[AI] read_music");
        m_doc.endUndo();
        // 2026-12-23: what was read in a simplified way (repeats played out, dynamic marks, grace notes left out) and
        // the next call, so the structure is one call away.
        QStringList notes;
        for (const std::string& n : s.notes) notes << q(n);
        const QString said = QStringLiteral("Read %1 and kept it in the model as \"%2\" (one undo step): %3.%4 Next: read_music op=summary gives its "
                                            "structure (form, roles, intensity) and a nodes call that puts it in space.")
                                 .arg(QFileInfo(path).fileName(), q(s.name), q(dn::music::summary(s)),
                                      notes.isEmpty() ? QString() : QStringLiteral(" Notes: %1.").arg(notes.join(QStringLiteral("; "))));
        say(QStringLiteral("[AI] read_music: %1").arg(q(dn::music::summary(s))));  // i18n: as is
        return {{"ok", true}, {"said", said}, {"score", scoreJson(s)}};
    }
    // A kept score: by name, or the only one.
    const std::vector<std::string> names = dn::music::scoreNames(m_doc);
    QStringList list;
    for (const std::string& n : names) list << q(n);
    std::string which = name;
    if (which.empty()) {
        if (names.size() == 1) which = names.front();
        else if (names.empty()) return fail(QStringLiteral("No score is kept in the model: read_music op=read path= reads one in (or ReadMusic)."));
        else return fail(QStringLiteral("Several scores are kept: give name= (%1).").arg(list.join(QStringLiteral(", "))));
    }
    dn::music::Score s;
    if (!dn::music::findScore(m_doc, which, s))
        return fail(QStringLiteral("No score \"%1\" in the model%2.").arg(q(which), list.isEmpty() ? QString() : QStringLiteral(" (kept: %1)").arg(list.join(QStringLiteral(", ")))));
    if (op == u"read") return {{"ok", true}, {"score", scoreJson(s)}};
    if (op == u"summary" || op == u"motifs" || op == u"form") {
        // Card 64B: the structure (core/MusicAnalysis.h), read only.
        const dn::music::Structure st = dn::music::analyse(s);
        const QJsonObject j = QJsonDocument::fromJson(QByteArray::fromStdString(dn::music::structureJson(s, st, op.toStdString()))).object();
        QString said;
        if (op == u"summary") said = q(dn::music::structureText(s, st)).trimmed();
        else if (op == u"motifs") {
            QStringList lines{QStringLiteral("%1 motif(s) in %2:").arg(st.motifs.size()).arg(q(which))};
            for (const auto& m : st.motifs) lines << q(dn::music::motifText(s, m));
            said = lines.join(QLatin1Char('\n'));
        } else {
            said = QStringLiteral("%1: %2 (%3)").arg(q(which), q(st.form.kind), q(st.form.letters));
        }
        QJsonObject o{{"ok", true}, {"said", said}};
        for (auto it = j.begin(); it != j.end(); ++it)
            if (it.key() != u"text") o.insert(it.key(), it.value());
        return o;
    }
    if (op != u"events") return fail(QStringLiteral("op is read, events, summary, motifs or form."));

    dn::music::Filter f;
    const QJsonValue part = req.value(QStringLiteral("part"));
    if (part.isDouble()) f.part = part.toInt();
    else if (part.isString() && !part.toString().trimmed().isEmpty()) f.partName = part.toString().trimmed().toStdString();
    f.voice = req.value(QStringLiteral("voice")).toInt(0);
    const QJsonArray bars = req.value(QStringLiteral("bars")).toArray();
    if (!bars.isEmpty()) {
        f.barFrom = bars.at(0).toInt();
        f.barTo = bars.size() > 1 ? bars.at(1).toInt() : f.barFrom;
    }
    const QJsonArray pitch = req.value(QStringLiteral("pitch")).toArray();
    if (!pitch.isEmpty()) {
        f.pitchMin = pitch.at(0).toInt(-1);
        f.pitchMax = pitch.size() > 1 ? pitch.at(1).toInt(-1) : -1;
    }
    f.rests = req.value(QStringLiteral("rests")).toBool(true);
    if (!f.partName.empty()) {
        bool known = false;
        for (const auto& p : s.parts) known = known || p.id == f.partName || p.name == f.partName;
        if (!known && QString::fromStdString(f.partName).toInt() <= 0) {
            QStringList parts;
            for (size_t i = 0; i < s.parts.size(); ++i) parts << QStringLiteral("%1 %2").arg(i + 1).arg(q(s.parts[i].name));
            return fail(QStringLiteral("No part \"%1\" in %2 (parts: %3).").arg(q(f.partName), q(which), parts.join(QStringLiteral(", "))));
        }
    }
    const std::vector<int> rows = dn::music::filtered(s, f);
    const int offset = std::max(0, req.value(QStringLiteral("offset")).toInt(0));
    const int count = std::clamp(req.value(QStringLiteral("count")).toInt(200), 1, 2000);
    QJsonArray table;
    for (int i = offset; i < int(rows.size()) && i < offset + count; ++i) {
        const dn::music::Event& e = s.events[size_t(rows[size_t(i)])];
        table.append(QJsonArray{e.start, e.duration, e.pitch, e.velocity, e.part, e.voice, e.bar, e.beat, e.seconds, e.secondsLength});
    }
    QJsonObject o{{"ok", true},
                  {"name", q(which)},
                  {"columns", QJsonArray{"start", "duration", "pitch", "velocity", "part", "voice", "bar", "beat", "seconds", "seconds_length"}},
                  {"rows", table},
                  {"total", int(rows.size())},
                  {"offset", offset}};
    if (offset + count < int(rows.size())) o["next_offset"] = offset + count;
    else o["done"] = true;
    return o;
}

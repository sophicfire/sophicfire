// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X2: MCP's storyboard tool (McpStoryboard.h).
#include "McpStoryboard.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QThread>

#include <algorithm>

namespace dnmcp::storyboard {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }
QString errorOf(const QJsonObject& r) { return r.value(QStringLiteral("error")).toString(QStringLiteral("refused")); }

// The first frame to build again up to `target` (not built, or changed since): -1 when all are current.
int firstToRun(const QJsonArray& frames, int target)
{
    target = std::min(target, int(frames.size()) - 1);
    for (int i = 0; i <= target; ++i) {
        const QJsonObject f = frames.at(i).toObject();
        if (!f.value(QStringLiteral("built")).toBool() || f.value(QStringLiteral("stale")).toBool()) return i;
    }
    return -1;
}

// Card 39X3: Sophicfire put the model back to the state after a built frame (or before the first) for the frames after it
// to be built again; said in the next step so the AI does not undo it again.
QString rewound(const QJsonObject& b)
{
    if (!b.contains(QStringLiteral("rewound_to"))) return {};
    const int to = b.value(QStringLiteral("rewound_to")).toInt();
    const int n = b.value(QStringLiteral("rewound_objects")).toInt();
    // Card 39X4: the layer table and the named views go back with the objects (also after the file was saved and opened).
    const bool layers = b.value(QStringLiteral("rewound_layers")).toBool(), views = b.value(QStringLiteral("rewound_views")).toBool();
    const QString also = layers && views ? QStringLiteral(", and the layers and named views too")
                         : layers        ? QStringLiteral(", and the layers too")
                         : views         ? QStringLiteral(", and the named views too")
                                         : QString();
    return (to < 0 ? QStringLiteral("Sophicfire already put the model back as it was before frame 1 (%1 objects changed%2)").arg(n).arg(also)
                   : QStringLiteral("Sophicfire already put the model back as it was after frame %1 was built (%2 objects changed%3)").arg(to + 1).arg(n).arg(also)) +
           QStringLiteral(": do not undo anything yourself; build on the model as it is now. ");
}

QString nextStep(const QJsonObject& b)
{
    const QString state = b.value(QStringLiteral("state")).toString();
    const QJsonArray frames = b.value(QStringLiteral("frames")).toArray();
    // The user, 2026-11-25 ("希望它写完先停住、等我确认再建"): the AI's reading of every frame is confirmed before it builds.
    bool allRead = !frames.isEmpty();
    for (const QJsonValue& f : frames) allRead = allRead && !f.toObject().value(QStringLiteral("method")).toString().isEmpty();
    if (state == u"confirmed" && !allRead)
        return QStringLiteral("next: the user confirmed the storyboard. Before building, write how you read every frame: storyboard op=methods "
                              "methods=[{frame, method (the command, e.g. ExtrudeSubD), targets (what it works on, e.g. the seat's 4 side edges)}]. "
                              "Then storyboard op=wait: the user checks your reading on the cards and confirms it (or corrects it). Do not change the "
                              "model before.");
    if (state == u"review")
        return QStringLiteral("next: waiting for the user to check your reading of each frame and confirm it (storyboard op=wait). Do not change the "
                              "model before.");
    if (state == u"confirmed") {
        const int from = std::max(0, firstToRun(frames, int(frames.size()) - 1));
        return QStringLiteral("next: the user confirmed the storyboard and your reading of it. ") + rewound(b) +
               QStringLiteral("Build it frame by frame from frame %1 (index %2), following each frame's sentence, method "
                              "and lines (read the lines' shapes against the reference image: a closed line is a face, an open one where a part grows, "
                              "a join where parts merge); after each frame, storyboard op=frame_done frame=<index> (its shot from the same view). "
                              "Take the user's changes as given.")
            .arg(from + 1)
            .arg(from);
    }
    if (state == u"run_to") {
        const int to = b.value(QStringLiteral("run_to")).toInt();
        const int from = firstToRun(frames, to);
        if (from < 0) return QStringLiteral("next: the user asked to build up to frame %1, and every frame up to it is built and current: nothing to build.").arg(to + 1);
        if (!rewound(b).isEmpty()) {
            bool allRead = true;
            for (int i = from; i <= std::min(to, int(frames.size()) - 1); ++i)
                allRead = allRead && !frames.at(i).toObject().value(QStringLiteral("method")).toString().isEmpty();
            return QStringLiteral("next: the user asked to build up to frame %1 again from frame %2. ").arg(to + 1).arg(from + 1) + rewound(b) +
                   (allRead ? QStringLiteral("Build frames %1 to %2, storyboard op=frame_done after each. Earlier frames stay.").arg(from + 1).arg(to + 1)
                            : QStringLiteral("The changed frames have no reading yet: write it first (storyboard op=methods for frames %1 to %2), then op=wait "
                                             "for the user to confirm it, then build them, op=frame_done after each. Earlier frames stay.")
                                  .arg(from + 1)
                                  .arg(to + 1));
        }
        return QStringLiteral("next: the user asked to build up to frame %1. Frames %2 to %1 changed or are not built: undo back to before frame %2 "
                              "(or rebuild those parts), then build frames %2 to %1, storyboard op=frame_done after each. Earlier frames stay.")
            .arg(to + 1)
            .arg(from + 1);
    }
    if (state == u"handed_over")
        return frames.isEmpty()
                   ? QStringLiteral("next: the user asks you to draft the storyboard: read the reference image, then op=write the kind, symmetry, "
                                    "strategy and 3 to 6 frames with their lines; the user confirms it.")
                   : QStringLiteral("next: the user drew first and hands it over: complete it with op=write (all frames, the user's included as they are): "
                                    "add the missing frames, methods and numbers, fill the hidden parts by symmetry; do not change a user's frame's "
                                    "meaning: write your remark to its note. The user confirms it after.");
    if (state == u"draft") return QStringLiteral("next: waiting for the user to confirm (storyboard op=wait). Do not change the model before.");
    return {};
}

}  // namespace

QString summary(const QJsonObject& b)
{
    QStringList out;
    const QJsonArray frames = b.value(QStringLiteral("frames")).toArray();
    const QJsonArray lines = b.value(QStringLiteral("lines")).toArray();
    QString state = b.value(QStringLiteral("state")).toString();
    if (state == u"run_to") state += QStringLiteral(" frame %1").arg(b.value(QStringLiteral("run_to")).toInt() + 1);
    out << QStringLiteral("storyboard: %1, %2 frames, %3 lines, revision %4%5")
               .arg(state)
               .arg(frames.size())
               .arg(lines.size())
               .arg(b.value(QStringLiteral("revision")).toInt())
               .arg(b.value(QStringLiteral("build_without_confirm")).toBool() ? QStringLiteral(" (the user builds without confirming)") : QString());
    const QJsonObject s = b.value(QStringLiteral("strategy")).toObject();
    if (!b.value(QStringLiteral("kind")).toString().isEmpty() || !s.value(QStringLiteral("approach")).toString().isEmpty())
        out << QStringLiteral("kind %1, symmetry %2, approach %3 (from %4): %5")
                   .arg(b.value(QStringLiteral("kind")).toString(), b.value(QStringLiteral("symmetry")).toString(), s.value(QStringLiteral("approach")).toString(),
                        s.value(QStringLiteral("source")).toString(), s.value(QStringLiteral("why")).toString());
    if (b.value(QStringLiteral("user_changed")).toBool()) {
        out << QStringLiteral("the user changed since your last write (theirs take precedence):");
        for (const auto& c : b.value(QStringLiteral("user_changes")).toArray()) out << QStringLiteral("  - ") + c.toString();
    }
    const QJsonArray images = b.value(QStringLiteral("images")).toArray();
    if (!images.isEmpty()) {
        QStringList im;
        for (const auto& v : images) im << v.toString();
        out << QStringLiteral("images (lines in their pixels, from the top left): ") + im.join(QStringLiteral(", "));
    }
    for (int i = 0; i < frames.size(); ++i) {
        const QJsonObject f = frames.at(i).toObject();
        QString st = f.value(QStringLiteral("built")).toBool() ? (f.value(QStringLiteral("stale")).toBool() ? QStringLiteral("built, changed since")
                                                                                                            : QStringLiteral("built"))
                                                               : QStringLiteral("not built");
        out << QStringLiteral("frame %1 (index %2, %3, %4): %5 — %6 [method: %7; on: %8]")
                   .arg(i + 1)
                   .arg(i)
                   .arg(f.value(QStringLiteral("source")).toString(), st, f.value(QStringLiteral("title")).toString(), f.value(QStringLiteral("does")).toString(),
                        f.value(QStringLiteral("method")).toString(), f.value(QStringLiteral("targets")).toString());
        if (!f.value(QStringLiteral("note")).toString().isEmpty()) out << QStringLiteral("  your note: ") + f.value(QStringLiteral("note")).toString();
        for (const auto& lv : lines) {
            const QJsonObject l = lv.toObject();
            if (l.value(QStringLiteral("frame")).toInt() != i) continue;
            QStringList pts;
            for (const auto& p : l.value(QStringLiteral("points")).toArray())
                pts << QStringLiteral("[%1,%2]").arg(p.toArray().at(0).toDouble()).arg(p.toArray().at(1).toDouble());
            out << QStringLiteral("  line %1 (%2, %3%4%5): %6")
                       .arg(l.value(QStringLiteral("id")).toString(),
                            l.value(QStringLiteral("closed")).toBool() ? QStringLiteral("closed: a face") : QStringLiteral("open: grows first to last"),
                            l.value(QStringLiteral("curve")).toBool() ? QStringLiteral("curve") : QStringLiteral("polyline"),
                            l.value(QStringLiteral("source")).toString() == u"user" ? QStringLiteral(", the user's") : QString(),
                            l.value(QStringLiteral("kind")).toString().isEmpty() ? QString() : QStringLiteral(", ") + l.value(QStringLiteral("kind")).toString(),
                            pts.join(QLatin1Char(' ')));
        }
    }
    for (const auto& jv : b.value(QStringLiteral("joins")).toArray()) {
        const QJsonObject j = jv.toObject();
        const QJsonArray at = j.value(QStringLiteral("at")).toArray();
        out << QStringLiteral("join (merge point): %1's %2 end with %3's %4 end at [%5,%6]")
                   .arg(j.value(QStringLiteral("a")).toString(), j.value(QStringLiteral("a_end")).toString(), j.value(QStringLiteral("b")).toString(),
                        j.value(QStringLiteral("b_end")).toString())
                   .arg(at.at(0).toDouble())
                   .arg(at.at(1).toDouble());
    }
    const QString next = nextStep(b);
    if (!next.isEmpty()) out << next;
    return out.join(QLatin1Char('\n'));
}

QJsonObject tool()
{
    return {
        {"name", "storyboard"},
        {"description",
         QStringLiteral(
             "Card 39X2: the modeling strategy as a storyboard, kept with the model and shown to the user in its own window (View > Modeling "
             "Strategy): frames in order (each: title, a sentence of what it does, a method, what it works on) and lines drawn on the reference "
             "image, in its pixels from the top left. A line has no kind the user picks: closed (back to its start) is a face, open is where a part "
             "grows (first point to last), and two ends joined are a merge point; the meaning comes from the shape and the frame's sentence. "
             "Draft it before building from an image: op=write, then op=wait for the user, who confirms it, or adjusts it first (drags points, "
             "changes a method), or draws first and hands it to you to complete. Nothing changes the model before the user confirms (unless they "
             "chose to build without confirming: the answer says so). Build frame by frame and call op=frame_done frame=i after each (its shot, from "
             "the same view each time, goes beside the plan). The user can ask to build up to a frame again: only the frames changed since are built "
             "again, and Sophicfire first puts the model back as it was after the last frame that stays (kept at each frame_done, saved with the "
             "file, with the layers and named views; the answer says so: then do not undo yourself). op=get (Read Only) reads it as it is, the user's changes first. op=write board={kind, symmetry, strategy: {approach, why, "
             "source}, images: [path], frames: [{title, does, method, targets, note}], lines: [{id, frame, points: [[x,y],...], closed, curve, kind}], "
             "joins: [{a, a_end: first|last, b, b_end}]} (Modeling): yours replace your earlier ones; a user's frame keeps its title, sentence and "
             "lines (your method and targets fill only what is empty; a remark on it goes to note), lines the user drew stay. Hidden parts (the far "
             "legs, the back) are yours to fill by symmetry, not the user's to draw. op=wait seconds=60 (Read Only, up to 600) waits until the user "
             "confirms, hands over or asks for a frame built, and says what to do next. op=methods methods=[{frame, method, targets}] (Modeling): "
             "after the user confirms and before building, how you read each frame (the command and what it works on), shown on its card; then "
             "op=wait: the user checks it and confirms again before you build (frame_done is refused until then). op=set_state state=building|done. The strategy part is "
             "the same as plan's structure level (kind, symmetry, strategy {approach, why, steps = the frames' titles, source}).")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                     {"enum", QJsonArray{"get", "write", "wait", "methods", "frame_done", "set_state"}},
                                                     {"description", QStringLiteral("get (default), write, wait, frame_done or set_state.")}}},
                                  {"board", QJsonObject{{"type", "object"}, {"description", QStringLiteral("write: the board (see the tool's description).")}}},
                                  {"seconds", prop("number", QStringLiteral("wait: how long at most (default 60, up to 600)."))},
                                  {"frame", prop("integer", QStringLiteral("frame_done: the frame's index, from 0."))},
                                  {"methods", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                          {"description", QStringLiteral("methods: [{frame: index, method: the command(s), targets: what it "
                                                                                         "works on}] for every frame, before building.")}}},
                                  {"camera", QJsonObject{{"type", "object"},
                                                         {"description", QStringLiteral("frame_done: {eye, target, lens} for the shots (default: the first shot's view, "
                                                                                        "else the Perspective view as it is).")}}},
                                  {"state", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"building", "done", "draft"}}, {"description", QStringLiteral("set_state.")}}},
                                  {"show", prop("boolean", QStringLiteral("write: open the window for the user (default true)."))}}}}},
    };
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e{
        {"storyboard",
         "{\"op\": \"write\", \"board\": {\"kind\": \"armchair\", \"symmetry\": \"x=0\", \"strategy\": {\"approach\": \"SubD box modeling\", \"why\": "
         "\"one cast piece\", \"source\": \"ai\"}, \"frames\": [{\"title\": \"seat\", \"does\": \"a 4x4 SubD plane at seat height\", \"method\": "
         "\"SubD plane\"}, {\"title\": \"legs\", \"does\": \"extrude the corner faces down along the lines\", \"method\": \"Extrude SubD faces\"}], "
         "\"lines\": [{\"frame\": 0, \"closed\": true, \"curve\": false, \"points\": [[352,600],[792,604],[930,528],[528,522]]}, {\"frame\": 1, "
         "\"points\": [[352,606],[268,790],[168,1036]]}]}}",
         "Draws the storyboard on the reference image for the user to confirm; then storyboard op=wait."},
    };
    return e;
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"storyboard") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("get"));
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("storyboard");
    if (op == u"wait") {
        const double seconds = std::clamp(a.value(QStringLiteral("seconds")).toDouble(60), 1.0, 600.0);
        QElapsedTimer t;
        t.start();
        QJsonObject r;
        for (;;) {  // bounded: at most `seconds`
            r = ask({{"cmd", "storyboard"}, {"op", "get"}, {"waiting", true}});  // the window shows that an AI is waiting
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            const QString state = r.value(QStringLiteral("board")).toObject().value(QStringLiteral("state")).toString();
            if (state == u"confirmed" || state == u"handed_over" || state == u"run_to") break;
            if (t.elapsed() > seconds * 1000) {
                return textResult(QStringLiteral("no answer from the user in %1 s (wait again, or read it with op=get).\n").arg(seconds) +
                                  summary(r.value(QStringLiteral("board")).toObject()));
            }
            QThread::msleep(400);
        }
        return textResult(summary(r.value(QStringLiteral("board")).toObject()));
    }
    if (op != u"get" && op != u"write" && op != u"methods" && op != u"frame_done" && op != u"set_state")
        return textResult(QStringLiteral("storyboard: op is get, write, wait, methods, frame_done or set_state."), true);
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
    QString text = summary(r.value(QStringLiteral("board")).toObject());
    if (op == u"write") {
        QStringList kept;
        for (const auto& k : r.value(QStringLiteral("kept")).toArray()) kept << QStringLiteral("  - ") + k.toString();
        if (!kept.isEmpty()) text = QStringLiteral("kept the user's:\n") + kept.join(QLatin1Char('\n')) + QLatin1Char('\n') + text;
        text = QStringLiteral("written and shown to the user.\n") + text;
    } else if (op == u"frame_done") {
        // card 39X4: the model after this frame is kept (in the file too, only what the model will not hold)
        text = QStringLiteral("frame %1's shot (%2) is beside its plan; the model as it is now is kept for building again from the next frame.\n")
                   .arg(a.value(QStringLiteral("frame")).toInt() + 1)
                   .arg(r.value(QStringLiteral("shot")).toString()) +
               text;
    }
    return textResult(text);
}

}  // namespace dnmcp::storyboard

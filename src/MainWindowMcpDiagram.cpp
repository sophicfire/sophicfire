// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41C (docs/commands/diagram.md, "MCP diagram"): the window's side of MCP's diagram tool (cmd "diagram").
//   op=draw (default)   source = storyboard | model | selection | groups | layers | analysis (41D) | example | curved_example | music (64D: a kept score, name=); view; frames;
//                       card 42B: kind = steps | exploded | program_stack | section_perspective, explode_by, gap, floor_height;
//                       style: built in or the user's (settings folder/diagram_styles), refused with the list when unknown;
//                       groups [{ids, title, caption, roles {id: role}}]; titles / captions (override the tiles' text);
//                       style; hidden = none (default) | light (default for storyboard steps) | style (card 58A); columns; export (an .svg, .pdf or .png path); image (default true): the sheet as a PNG;
//                       svg: the SVG text too. Answers the tiles, the checks and the notes.
//   op=roles            ids, role (or "none"), outline: kept in the objects' user text, one undo step.
//   op=sequence         steps [{title, caption}] (or sentence "六步：场地 / 挤出 / ..."): the storyboard's frames, one per step,
//                       ready to build (the user's sentence is the go-ahead); replace=true when a storyboard is there.
//   op=step_done        frame: the model as it is now is that step (the storyboard's frame_done: its checkpoint and shot).
#include <QBuffer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

#include "DiagramPaint.h"
#include "DiagramWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "StrategyBoard.h"
#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/DiagramStoryboard.h"
#include "core/DiagramViews.h"
#include "core/Document.h"
#include "core/MusicDiagram.h"
#include "core/Storyboard.h"

namespace {

QJsonObject dgFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QJsonObject checkJson(const dn::DiagramCheck& c)
{
    QJsonArray problems;
    for (const auto& p : c.problems) problems.append(QString::fromStdString(p));
    QJsonArray notes;
    for (const auto& n : c.notes) notes.append(QString::fromStdString(n));
    return {{"ok", c.ok()},
            {"notes", notes},
            {"all_seen", c.allSeen},
            {"problems", problems},
            {"text_band_clear", c.textBandClear},
            {"red_only_operated", c.redOnlyOperated},
            {"figures_on_ground", c.figuresOnGround},
            {"ghosts_present", c.ghostsPresent},
            {"hidden_edges_present", c.hiddenEdgesPresent}};
}

// "六步：场地 / 挤出 / 挖庭院 / ..." -> the step words.
QStringList stepsOfSentence(const QString& sentence)
{
    QString s = sentence;
    const int colon = std::max(int(s.indexOf(QChar(0xFF1A))), int(s.indexOf(u':')));
    if (colon >= 0) s = s.mid(colon + 1);
    QStringList out;
    for (QString part : s.split(QRegularExpression(QStringLiteral("[/／;；→、|]")), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        if (!part.isEmpty()) out << part;
    }
    return out;
}

}  // namespace

QJsonObject MainWindow::mcpDiagramRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("draw"));
    if (op == u"roles" && req.contains(QStringLiteral("frame")) && !req.contains(QStringLiteral("bands"))) {
        // Card 44G: an earlier frame's marks changed in one call: back to that frame (edit_step), the roles set, the frame
        // kept again (step_done, the later frames played again on top). Three undo steps, as by hand.
        if (!req.value(QStringLiteral("frame")).isDouble()) return dgFail(QStringLiteral("roles: frame is a frame index from 0."));
        const int frame = req.value(QStringLiteral("frame")).toInt();
        const dn::board::Board b = storyboard();
        if (frame < 0 || frame >= int(b.frames.size()) || !b.frames[size_t(frame)].built)
            return dgFail(QStringLiteral("roles: frame=%1 is not a built frame (frame indices from 0; %2 frames). Leave frame out to set roles on the model as it is now.")
                              .arg(frame)
                              .arg(b.frames.size()));
        const bool already = b.rewoundTo == frame;  // the model is that frame already (edit_step done before)
        if (!already) {
            const QJsonObject e = mcpDiagramRequest({{"op", "edit_step"}, {"frame", frame}});
            if (!e.value(QStringLiteral("ok")).toBool()) return e;
        }
        QJsonObject inner = req;
        inner.remove(QStringLiteral("frame"));
        const QJsonObject r = mcpDiagramRequest(inner);
        const QJsonObject d = mcpDiagramRequest({{"op", "step_done"}, {"frame", frame}});
        if (!r.value(QStringLiteral("ok")).toBool()) {
            QJsonObject f = r;
            f["error"] = r.value(QStringLiteral("error")).toString() + QStringLiteral(" (frame index %1 was kept again as it was.)").arg(frame);
            return f;
        }
        QJsonObject out = r;
        out["frame"] = frame;
        QJsonObject done = d;
        done.remove(QStringLiteral("png"));
        out["step_done"] = done;
        if (!d.value(QStringLiteral("ok")).toBool()) out["ok"] = false, out["error"] = QStringLiteral("roles were set but frame index %1 could not be kept: %2").arg(frame).arg(d.value(QStringLiteral("error")).toString());
        return out;
    }
    if (op == u"roles" && req.value(QStringLiteral("roles")).isObject()) {
        // Card 46C (44G's fresh agent: context, lot and person took three calls): several roles in one call,
        // roles={"12": "context", "13": "lot", "14": {"role": "label", "text": "28 m"}}; one undo step. Every role is
        // checked before anything changes.
        const QJsonObject table = req.value(QStringLiteral("roles")).toObject();
        if (table.isEmpty()) return dgFail(QStringLiteral("roles: roles={\"12\": \"context\", \"13\": \"lot\"} (id: role; a role or none)."));
        const auto names = dn::diagramRoleNames();
        struct Set {
            dn::ObjectId id;
            std::string role, outline, text;
            bool hasRole = false, hasOutline = false, hasText = false;
        };
        std::vector<Set> sets;
        for (auto it = table.begin(); it != table.end(); ++it) {
            bool okId = false;
            const qlonglong id = it.key().trimmed().toLongLong(&okId);
            if (!okId || id <= 0) return dgFail(QStringLiteral("roles: %1 is not an object id (roles={\"12\": \"context\"}).").arg(it.key()));
            Set s;
            s.id = dn::ObjectId(id);
            if (it.value().isString()) {
                s.role = it.value().toString().trimmed().toLower().toStdString();
                s.hasRole = true;
            } else if (it.value().isObject()) {
                const QJsonObject o = it.value().toObject();
                s.hasRole = o.contains(QStringLiteral("role"));
                s.role = o.value(QStringLiteral("role")).toString().trimmed().toLower().toStdString();
                s.hasOutline = o.contains(QStringLiteral("outline"));
                s.outline = o.value(QStringLiteral("outline")).toString().trimmed().toLower().toStdString();
                s.hasText = o.contains(QStringLiteral("text"));
                s.text = o.value(QStringLiteral("text")).toString().toStdString();
            } else {
                return dgFail(QStringLiteral("roles: object %1's role is a name (\"context\") or {role, outline, text}.").arg(id));
            }
            if (s.role == "none") s.role.clear();
            if (s.hasRole && std::find(names.begin(), names.end(), s.role) == names.end())
                return dgFail(QStringLiteral("roles: object %1: no role %2 (nothing was changed). Roles: context, lot, person, tree, arrow, program:res ... or none.")
                                  .arg(id)
                                  .arg(QString::fromStdString(s.role)));
            if (s.hasOutline && s.outline != "none" && s.outline != "dashed" && s.outline != "solid" && !s.outline.empty())
                return dgFail(QStringLiteral("roles: object %1: outline is none, dashed or solid (nothing was changed).").arg(id));
            sets.push_back(std::move(s));
        }
        m_doc.beginUndo(QStringLiteral("[AI] %1").arg(qtr("Diagram role")).toStdString());
        int changed = 0;
        QJsonArray missing;
        QJsonObject done;
        for (const Set& s : sets) {
            const dn::Object* o = m_doc.find(s.id);
            if (!o) {
                missing.append(double(s.id));
                continue;
            }
            auto strings = o->userStrings;
            auto put = [&](const std::string& k, const std::string& value) {
                strings.erase(std::remove_if(strings.begin(), strings.end(), [&](const auto& kv) { return kv.first == k; }), strings.end());
                if (!value.empty()) strings.emplace_back(k, value);
            };
            if (s.hasRole) put(dn::kDiagramRoleKey, s.role);
            if (s.hasOutline) put(dn::kDiagramOutlineKey, s.outline);
            if (s.hasText) put(dn::kDiagramTextKey, s.text);
            if (m_doc.setObjectUserStrings(s.id, strings)) {
                ++changed;
                done[QString::number(qlonglong(s.id))] = s.role.empty() ? QStringLiteral("plain") : QString::fromStdString(s.role);
            }
        }
        m_doc.endUndo();
        if (m_diagramWindow && m_diagramWindow->isVisible()) m_diagramWindow->refresh();
        say(QStringLiteral("[AI] ") + qtr("Diagram: roles set on %1 of %2 objects.", changed, int(sets.size())));
        return {{"ok", true}, {"changed", changed}, {"missing", missing}, {"set", done}};
    }
    if (op == u"roles") {
        QJsonArray ids = req.value(QStringLiteral("ids")).toArray();
        if (req.value(QStringLiteral("id")).isDouble()) ids.append(req.value(QStringLiteral("id")));
        if (ids.isEmpty()) return dgFail(QStringLiteral("roles: give ids=[...] (get_scene lists them)."));
        if (req.contains(QStringLiteral("bands"))) {
            // Card 42D (batch42_plan.md, item 3): one mass, several programmes by height. bands=[{to: z, role}, ..., {role}]
            // bottom first, `to` the band's top in model units (the last one runs to the top): each solid is cut across at
            // those heights (the model changes: the pieces replace it, one undo step) and each piece gets its band's role.
            const QJsonArray bands = req.value(QStringLiteral("bands")).toArray();
            if (bands.isEmpty()) return dgFail(QStringLiteral("roles: bands=[{to: 4500, role: \"program:com\"}, {role: \"program:res\"}], bottom first."));
            const auto names = dn::diagramRoleNames();
            std::vector<double> zs;
            std::vector<std::string> roles;
            for (int i = 0; i < bands.size(); ++i) {
                const QJsonObject bd = bands.at(i).toObject();
                std::string role = bd.value(QStringLiteral("role")).toString().trimmed().toLower().toStdString();
                if (role == "none") role.clear();
                if (std::find(names.begin(), names.end(), role) == names.end())
                    return dgFail(QStringLiteral("roles: band %1's role %2 is not a role (program:res, program:com ... or none).").arg(i).arg(QString::fromStdString(role)));
                roles.push_back(role);
                if (i + 1 < bands.size()) {
                    if (!bd.value(QStringLiteral("to")).isDouble())
                        return dgFail(QStringLiteral("roles: band %1 needs to= (its top, a z in model units); only the last band runs to the top.").arg(i));
                    const double z = bd.value(QStringLiteral("to")).toDouble();
                    if (!zs.empty() && z <= zs.back()) return dgFail(QStringLiteral("roles: the bands' to= go up, bottom first."));
                    zs.push_back(z);
                }
            }
            struct Made {
                dn::ObjectId from;
                std::vector<dn::HeightPiece> pieces;
            };
            std::vector<Made> made;
            QStringList notes;
            for (const auto& v : ids) {
                const dn::ObjectId id = dn::ObjectId(v.toDouble());
                const dn::Object* o = m_doc.find(id);
                std::unique_ptr<ON_Brep> brep;
                if (o && o->geometry) {
                    if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get())) brep = std::make_unique<ON_Brep>(*b);
                    else if (const ON_Extrusion* e = ON_Extrusion::Cast(o->geometry.get())) brep.reset(e->BrepForm());
                }
                if (!brep || !brep->IsSolid()) return dgFail(QStringLiteral("roles: bands cut closed solids; object %1 is not one. Nothing was changed.").arg(id));
                std::string why, note;
                auto pieces = dn::splitAtHeights(*brep, zs, m_doc.absoluteTolerance(), why, &note);
                if (pieces.empty()) return dgFail(QStringLiteral("roles: object %1: %2 Nothing was changed.").arg(id).arg(QString::fromStdString(why)));
                if (!note.empty()) notes << QString::fromStdString(note);
                made.push_back({id, std::move(pieces)});
            }
            m_doc.beginUndo(QStringLiteral("[AI] %1").arg(qtr("Diagram: programme bands")).toStdString());
            QJsonArray out;
            for (auto& m : made) {
                const dn::Object* o = m_doc.find(m.from);
                const int layer = o->layer;
                const ON_Plane frame = o->frame;
                auto strings = o->userStrings;
                const std::string name = o->name;
                QJsonArray pieces;
                for (auto& p : m.pieces) {
                    const dn::ObjectId nid = m_doc.add(*p.brep, layer, &frame);
                    if (!nid) continue;
                    const std::string& role = roles[size_t(std::min<int>(p.band, int(roles.size()) - 1))];
                    auto s = strings;
                    s.erase(std::remove_if(s.begin(), s.end(), [](const auto& kv) { return kv.first == dn::kDiagramRoleKey; }), s.end());
                    if (!role.empty()) s.emplace_back(dn::kDiagramRoleKey, role);
                    m_doc.setObjectUserStrings(nid, s);
                    if (!name.empty()) m_doc.setObjectName(nid, name);
                    pieces.append(QJsonObject{{"id", double(nid)}, {"band", p.band}, {"role", QString::fromStdString(role)}});
                }
                m_doc.remove(m.from);
                out.append(QJsonObject{{"from", double(m.from)}, {"pieces", pieces}});
            }
            m_doc.endUndo();
            if (m_diagramWindow && m_diagramWindow->isVisible()) m_diagramWindow->refresh();
            say(QStringLiteral("[AI] ") + qtr("Diagram: %1 masses cut into programme bands.", int(made.size())));
            QJsonObject r{{"ok", true}, {"bands", out}};
            if (!notes.isEmpty()) r["note"] = notes.join(QLatin1Char(' '));
            return r;
        }
        const bool hasRole = req.contains(QStringLiteral("role")), hasOutline = req.contains(QStringLiteral("outline"));
        if (!hasRole && !hasOutline) return dgFail(QStringLiteral("roles: give role= (or none) and/or outline= (none, dashed, solid)."));
        std::string role = req.value(QStringLiteral("role")).toString().trimmed().toLower().toStdString();
        if (role == "none") role.clear();
        if (hasRole) {
            const auto names = dn::diagramRoleNames();
            if (std::find(names.begin(), names.end(), role) == names.end()) {
                QStringList all;
                for (const auto& n : names)
                    if (!n.empty()) all << QString::fromStdString(n);
                return dgFail(QStringLiteral("roles: no role %1. Roles: %2, or none.").arg(QString::fromStdString(role), all.join(QStringLiteral(", "))));
            }
        }
        std::string outline = req.value(QStringLiteral("outline")).toString().trimmed().toLower().toStdString();
        if (hasOutline && outline != "none" && outline != "dashed" && outline != "solid" && !outline.empty())
            return dgFail(QStringLiteral("roles: outline is none, dashed or solid."));
        m_doc.beginUndo(QStringLiteral("[AI] %1").arg(qtr("Diagram role")).toStdString());
        int changed = 0;
        QJsonArray missing;
        for (const auto& v : ids) {
            const dn::ObjectId id = dn::ObjectId(v.toDouble());
            const dn::Object* o = m_doc.find(id);
            if (!o) {
                missing.append(v);
                continue;
            }
            auto strings = o->userStrings;
            auto put = [&](const std::string& k, const std::string& value) {
                strings.erase(std::remove_if(strings.begin(), strings.end(), [&](const auto& kv) { return kv.first == k; }), strings.end());
                if (!value.empty()) strings.emplace_back(k, value);
            };
            if (hasRole) put(dn::kDiagramRoleKey, role);
            if (hasOutline) put(dn::kDiagramOutlineKey, outline);
            if (req.contains(QStringLiteral("text"))) put(dn::kDiagramTextKey, req.value(QStringLiteral("text")).toString().toStdString());
            changed += m_doc.setObjectUserStrings(id, strings) ? 1 : 0;
        }
        m_doc.endUndo();
        if (m_diagramWindow && m_diagramWindow->isVisible()) m_diagramWindow->refresh();
        say(QStringLiteral("[AI] ") + qtr("Diagram: %1 of %2 objects now %3.", changed, int(ids.size()),
                                         role.empty() ? qtr("plain masses") : QString::fromStdString(role)));
        return {{"ok", true}, {"changed", changed}, {"missing", missing}, {"role", QString::fromStdString(role)}};
    }
    if (op == u"sequence") {
        QJsonArray steps = req.value(QStringLiteral("steps")).toArray();
        if (steps.isEmpty() && req.value(QStringLiteral("source")).toString().toLower() == u"music") {
            // Card 64D: the music sheet's four steps as the storyboard's frames, each with the nodes that make it.
            dn::music::Score sc;
            dn::music::SpaceSheet ss;
            std::string why;
            if (!dn::music::keptScore(m_doc, req.value(QStringLiteral("name")).toString().trimmed().toStdString(), sc, why) || !dn::music::spaceSheet(sc, ss, why))
                return dgFail(QStringLiteral("sequence source=music: %1.").arg(QString::fromStdString(why)));
            for (size_t i = 0; i < ss.steps.size(); ++i)
                steps.append(QJsonObject{{"title", QString::fromStdString(ss.steps[i].title)}, {"caption", QString::fromStdString(ss.steps[i].caption)},
                                         {"method", QString::fromStdString(ss.methods[i])}, {"targets", QString::fromStdString(sc.name)}});
        }
        if (steps.isEmpty())
            for (const QString& w : stepsOfSentence(req.value(QStringLiteral("sentence")).toString())) steps.append(QJsonObject{{"title", w}});
        if (steps.isEmpty()) return dgFail(QStringLiteral("sequence: give steps=[{title, caption}] or a sentence (\"六步：场地 / 挤出 / ...\")."));
        dn::board::Board b = storyboard();
        if (!b.frames.empty() && !req.value(QStringLiteral("replace")).toBool())
            return dgFail(QStringLiteral("sequence: the model already has a storyboard with %1 frames; replace=true puts the steps in its place "
                                         "(or draw from it: diagram source=storyboard).").arg(b.frames.size()));
        dn::board::Board nb;
        nb.kind = "diagram";
        nb.approach = "step diagram";
        nb.why = req.value(QStringLiteral("sentence")).toString().toStdString();
        nb.source = "ai";
        for (const auto& v : steps) {
            const QJsonObject s = v.toObject();
            dn::board::Frame f;
            f.title = s.value(QStringLiteral("title")).toString().trimmed().toStdString();
            f.does = s.value(QStringLiteral("caption")).toString().trimmed().toStdString();
            f.method = s.value(QStringLiteral("method")).toString(QStringLiteral("diagram step")).toStdString();
            f.targets = s.value(QStringLiteral("targets")).toString().toStdString();
            if (f.title.empty()) return dgFail(QStringLiteral("sequence: every step needs a title."));
            nb.frames.push_back(std::move(f));
        }
        // The user's sentence is the go-ahead: the frames are ready to build (no confirming step).
        nb.state = "building";
        nb.buildWithoutConfirm = true;
        nb.revision = b.revision + 1;
        {
            const std::string step = QStringLiteral("[AI] %1").arg(qtr("Diagram: %1 steps", QString::number(nb.frames.size()))).toStdString();
            const bool own = !m_doc.recording();
            if (own) m_doc.beginUndo(step);
            m_doc.setFrameCheckpoints({});  // another storyboard: earlier frames' models do not apply
            storyboardCheckpoint(-1);       // the model before the first step
            keepStoryboard(nb, step);
            if (own) m_doc.endUndo();
        }
        if (req.value(QStringLiteral("show")).toBool(true)) showStoryboardLater();
        say(QStringLiteral("[AI] ") + qtr("Diagram: %1 steps written to the storyboard; each is built on the model, then drawn.", QString::number(nb.frames.size())));
        QJsonArray titles;
        for (const auto& f : nb.frames) titles.append(QString::fromStdString(f.title));
        return {{"ok", true}, {"frames", titles}};
    }
    if (op == u"step_done") {
        // Card 42D (batch42_plan.md, item 2). Frames are counted from 0 everywhere in MCP ("frame index i"; the storyboard
        // window's cards show i + 1).
        dn::board::Board b = storyboard();
        if (!req.value(QStringLiteral("frame")).isDouble()) return dgFail(QStringLiteral("step_done: give frame=<index> (from 0)."));
        const int frame = req.value(QStringLiteral("frame")).toInt();
        if (frame < 0 || frame >= int(b.frames.size()))
            return dgFail(QStringLiteral("step_done: frame is a frame index from 0 to %1 (%2 frames).").arg(int(b.frames.size()) - 1).arg(b.frames.size()));
        // A later frame built (and not to be built again) means the model holds what it added: kept as this frame, those
        // objects would show up a step early. The model is to go back to this frame first (op=edit_step).
        QStringList laterBuilt;
        for (int j = frame + 1; j < int(b.frames.size()); ++j)
            if (b.frames[size_t(j)].built && !b.frames[size_t(j)].stale) laterBuilt << QString::number(j);
        const bool editing = b.rewoundTo == frame || b.rewoundTo == frame - 1;
        if (!laterBuilt.isEmpty() && !editing && !req.value(QStringLiteral("force")).toBool())
            return dgFail(QStringLiteral("step_done: frame index %1 is earlier than frames already built (index %2), and the model holds what they "
                                         "added: kept now, those objects would be part of frame %1. To change frame %1: diagram op=edit_step frame=%1 "
                                         "(the model goes back to frame %1 as it was built), change it, then step_done frame=%1; the later frames "
                                         "are then played again on top where they can be. force=true keeps the model as it is now as frame %1.")
                              .arg(frame)
                              .arg(laterBuilt.join(QStringLiteral(", "))));
        const dn::FrameCheckpoints old = m_doc.frameCheckpoints();  // before this frame_done replaces this frame's
        dn::Objects before;
        if (const auto it = old.find(frame - 1); it != old.end() && it->second) before = it->second->objects;
        const dn::board::FrameChange change = dn::board::frameChange(before, m_doc.objects(), m_doc.absoluteTolerance());
        const std::string changeText = dn::board::frameChangeText(change, m_doc.objects());
        QJsonObject r = mcpStoryboardRequest({{"cmd", "storyboard"}, {"op", "frame_done"}, {"frame", frame}});
        if (!r.value(QStringLiteral("ok")).toBool()) return r;
        r.remove(QStringLiteral("board"));
        r["frame"] = frame;
        r["changed"] = QString::fromStdString(changeText);
        QJsonArray warnings;
        for (const auto& w : change.warnings) warnings.append(QString::fromStdString(w));
        // The frames after an edited one: each played again on top (what it added, changed and removed, by object) when the
        // edit left what it touches as it was; the first that cannot be is to be built again by hand, with those after it.
        QJsonArray replayed, rebuild;
        if (editing) {
            bool stop = false;
            for (int j = frame + 1; j < int(b.frames.size()); ++j) {
                if (!b.frames[size_t(j)].built) break;
                const auto bj = old.find(j - 1), aj = old.find(j);
                std::string why = "its model was not kept";
                int n = 0;
                bool ok = false;
                if (!stop && bj != old.end() && aj != old.end() && bj->second && aj->second) {
                    m_doc.beginUndo(QStringLiteral("[AI] %1").arg(qtr("Storyboard: frame %1 played again", QString::number(j + 1))).toStdString());
                    ok = dn::board::replayFrame(m_doc, bj->second->objects, aj->second->objects, &why, &n);
                    m_doc.endUndo();
                }
                if (ok) {
                    const QJsonObject d = mcpStoryboardRequest({{"cmd", "storyboard"}, {"op", "frame_done"}, {"frame", j}});
                    ok = d.value(QStringLiteral("ok")).toBool();
                    if (!ok) why = d.value(QStringLiteral("error")).toString().toStdString();
                }
                if (ok) {
                    replayed.append(QStringLiteral("frame index %1 (%2 objects)").arg(j).arg(n));
                    continue;
                }
                rebuild.append(stop ? QStringLiteral("frame index %1").arg(j) : QStringLiteral("frame index %1: %2").arg(j).arg(QString::fromStdString(why)));
                stop = true;
            }
        }
        if (!replayed.isEmpty()) r["replayed"] = replayed;
        if (!rebuild.isEmpty()) r["rebuild"] = rebuild;
        if (!warnings.isEmpty()) r["warnings"] = warnings;
        // What this step shows, as drawn from the storyboard (roles found by comparing with the step before).
        const dn::DiagramStoryboardSteps s = dn::diagramStepsFromStoryboard(m_doc, storyboard(), {frame});
        QJsonObject counts;
        if (!s.steps.empty())
            for (const auto& o : s.steps.front().objects) {
                const QString k = o.role.empty() ? QStringLiteral("plain") : QString::fromStdString(o.role);
                counts[k] = counts.value(k).toInt() + 1;
            }
        r["roles"] = counts;
        return r;
    }
    if (op == u"edit_step") {
        // Card 42D: the model put back to frame `frame` as it was built (its checkpoint), to be changed and step_done again;
        // the frames after it are marked to be built again (step_done then plays them again on top where it can).
        dn::board::Board b = storyboard();
        if (!req.value(QStringLiteral("frame")).isDouble()) return dgFail(QStringLiteral("edit_step: give frame=<index> (from 0)."));
        const int frame = req.value(QStringLiteral("frame")).toInt();
        if (frame < 0 || frame >= int(b.frames.size()))
            return dgFail(QStringLiteral("edit_step: frame is a frame index from 0 to %1.").arg(int(b.frames.size()) - 1));
        if (!b.frames[size_t(frame)].built)
            return dgFail(QStringLiteral("edit_step: frame index %1 is not built yet: build it, then step_done frame=%1.").arg(frame));
        const auto it = m_doc.frameCheckpoints().find(frame);
        if (it == m_doc.frameCheckpoints().end() || !it->second)
            return dgFail(QStringLiteral("edit_step: the model of frame index %1 was not kept (an older file?): change it by hand.").arg(frame));
        const auto cp = it->second;
        const std::string step = QStringLiteral("[AI] %1").arg(qtr("Storyboard: back to frame %1 to change it", QString::number(frame + 1))).toStdString();
        const bool own = !m_doc.recording();
        if (own) m_doc.beginUndo(step);
        bool layers = false, views = false;
        const int n = dn::board::rewindModel(m_doc, *cp, &layers, &views);
        QJsonArray later;
        for (int j = frame + 1; j < int(b.frames.size()); ++j)
            if (b.frames[size_t(j)].built) {
                b.frames[size_t(j)].stale = true;
                later.append(j);
            }
        b.rewoundTo = frame, b.rewoundObjects = n, b.rewoundLayers = layers, b.rewoundViews = views;
        if (b.state == "done") b.state = "building";
        ++b.revision;
        keepStoryboard(b, step);
        if (own) m_doc.endUndo();
        if (m_storyboard) m_storyboard->setBoard(b);
        say(QStringLiteral("[AI] ") + qtr("Storyboard: the model is back to frame %1 to change it.", QString::number(frame + 1)));
        return {{"ok", true}, {"frame", frame}, {"objects_changed", n}, {"later", later}};
    }
    if (op == u"analysis") return mcpAnalysisRequest(req);  // card 41F: MainWindowAnalysis.cpp
    if (op == u"view") return mcpDiagramViewRequest(req);    // card 51D: MainWindowDiagramViews.cpp
    if (op != u"draw") return dgFail(QStringLiteral("op is draw, roles, sequence, step_done, edit_step, analysis or view."));

    // ---- draw
    const QString source = req.value(QStringLiteral("source")).toString().toLower();
    const QString viewName = req.value(QStringLiteral("view")).toString(QStringLiteral("axon")).toLower();
    const QStringList views = {QStringLiteral("axon"), QStringLiteral("plan"), QStringLiteral("section"), QStringLiteral("viewport")};
    const int view = views.indexOf(viewName);
    if (view < 0) return dgFail(QStringLiteral("view is axon, plan, section or viewport."));
    std::vector<std::string> notes;
    // Card 41D: the node graph's analysis layers (Sun / Field / Wind / Sight Diagram nodes), a sheet each.
    if (source == u"analysis") {
        if (view > 1) return dgFail(QStringLiteral("source=analysis: view is axon or plan (leave it out: each kind's own)."));
        QString why;
        dn::DiagramCheck check;
        const dn::DiagramSheet sheet =
            diagramAnalysisSheet(req.contains(QStringLiteral("view")) ? view : -1, req.value(QStringLiteral("heat_map")).toBool(), &why, &check);
        if (sheet.tiles.empty()) return dgFail(why);
        QJsonObject out{{"ok", true}, {"width", sheet.width}, {"height", sheet.height}, {"checks", checkJson(check)}};
        QJsonArray tiles;
        for (const auto& t : sheet.tiles)
            tiles.append(QJsonObject{{"number", QString::fromStdString(t.number)}, {"title", QString::fromStdString(t.title)},
                                     {"caption", QString::fromStdString(t.caption)}, {"items", int(t.items.size())}});
        out["tiles"] = tiles;
        out["style"] = QString::fromStdString(sheet.style ? sheet.style->id : dn::diagramStyle().id);
        const QString path = req.value(QStringLiteral("export")).toString().trimmed();
        if (!path.isEmpty()) {
            const QString ext = QFileInfo(path).suffix().toLower();
            if (!QFileInfo(path).isAbsolute()) return dgFail(QStringLiteral("export: give the file's whole path (/folder/diagram.svg)."));
            if (ext != u"svg" && ext != u"pdf" && ext != u"png") return dgFail(QStringLiteral("export: the path ends in .svg, .pdf or .png."));
            if (!writeDiagramFile(sheet, path, &why)) return dgFail(QStringLiteral("export: %1 was not written: %2").arg(path, why));
            out["exported"] = path;
        }
        if (req.value(QStringLiteral("svg")).toBool()) out["svg"] = QString::fromStdString(dn::diagramSvg(sheet));
        if (req.value(QStringLiteral("image")).toBool(true)) {
            const QImage img = diagramImage(sheet, std::clamp(req.value(QStringLiteral("image_scale")).toDouble(std::clamp(900.0 / std::max(1.0, sheet.width), 1.0, 2.0)), 0.25, 3.0));
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            out["png"] = QString::fromLatin1(png.toBase64());
        }
        return out;
    }
    dn::DiagramRequest rq;
    const QString title = req.value(QStringLiteral("title")).toString(), caption = req.value(QStringLiteral("caption")).toString();
    if (source == u"groups" || (source.isEmpty() && req.contains(QStringLiteral("groups")))) {
        const QJsonArray groups = req.value(QStringLiteral("groups")).toArray();
        if (groups.isEmpty()) return dgFail(QStringLiteral("groups: [{ids: [...], title, caption, roles: {\"id\": role}}], one tile each."));
        rq = diagramRequestFor(2, view, QString(), QString());  // the view and units; its steps are replaced
        rq.steps.clear();
        for (const auto& gv : groups) {
            const QJsonObject g = gv.toObject();
            std::vector<dn::ObjectId> ids;
            for (const auto& v : g.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
            if (ids.empty()) return dgFail(QStringLiteral("groups: each group needs ids."));
            dn::DiagramStep st = dn::diagramStepFromDocument(m_doc, ids, g.value(QStringLiteral("title")).toString().toStdString(),
                                                             g.value(QStringLiteral("caption")).toString().toStdString());
            const QJsonObject roles = g.value(QStringLiteral("roles")).toObject();
            for (auto& o : st.objects) {
                const QString k = QString::number(o.id);
                if (roles.contains(k)) {
                    std::string r = roles.value(k).toString().toLower().toStdString();
                    o.role = r == "none" ? std::string() : r;
                }
            }
            st.changed = g.value(QStringLiteral("changed")).toBool();  // the AI says this tile changes the masses of the one before
            rq.steps.push_back(std::move(st));
        }
    } else if (!req.value(QStringLiteral("ids")).toArray().isEmpty() &&
               (source.isEmpty() || source == u"selection" || source == u"model" || source == u"ids")) {
        // Card 58H (batch46 line 200): ids= given draw those objects, whatever is selected (they used to be overridden by
        // the selection, or ignored for the whole model): one tile, as a group of them would be.
        std::vector<dn::ObjectId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
        for (dn::ObjectId id : ids)
            if (!m_doc.find(id)) return dgFail(QStringLiteral("ids: there is no object %1 (get_scene lists them).").arg(qlonglong(id)));
        rq = diagramRequestFor(2, view, QString(), QString());  // the view and units; its steps are replaced
        rq.steps.clear();
        rq.steps.push_back(dn::diagramStepFromDocument(m_doc, ids, title.toStdString(), caption.toStdString()));
    } else if (source == u"music") {
        // Card 64D: a kept score as the four-step sheet score -> rhythm -> grid -> mass (core/MusicDiagram.h).
        dn::music::Score sc;
        dn::music::SpaceSheet ss;
        std::string why;
        if (!dn::music::keptScore(m_doc, req.value(QStringLiteral("name")).toString().trimmed().toStdString(), sc, why) || !dn::music::spaceSheet(sc, ss, why))
            return dgFail(QStringLiteral("source=music: %1.").arg(QString::fromStdString(why)));
        if (view > 1) return dgFail(QStringLiteral("source=music: view is axon or plan."));
        rq = dn::music::spaceSheetRequest(ss);
        if (view == 1) rq.view.kind = dn::DiagramViewKind::Plan;
        notes = ss.notes;
    } else {
        int src = 2;
        if (source.isEmpty()) src = diagramStoryboardReady() ? 5 : !m_doc.selected().empty() ? 0 : 2;
        else if (source == u"storyboard") src = 5;
        else if (source == u"model" || source == u"all") src = 2;
        else if (source == u"selection") src = 0;
        else if (source == u"layers") src = 1;
        else if (source == u"example") src = 3;
        else if (source == u"curved_example") src = 4;
        else return dgFail(QStringLiteral("source is storyboard, model, selection, groups, layers, analysis, example or curved_example."));
        if (src == 0 && m_doc.selected().empty()) return dgFail(QStringLiteral("source=selection: nothing is selected."));
        rq = diagramRequestFor(src, view, title, caption, &notes);
        if (src == 5) {
            // Only some frames.
            const QJsonArray fr = req.value(QStringLiteral("frames")).toArray();
            if (!fr.isEmpty()) {
                std::vector<int> only;
                for (const auto& v : fr) only.push_back(v.toInt());
                notes.clear();
                dn::DiagramStoryboardSteps s = dn::diagramStepsFromStoryboard(m_doc, storyboard(), only);
                rq.steps = std::move(s.steps);
                notes = s.notes;
            }
            if (rq.steps.empty())
                return dgFail(QStringLiteral("source=storyboard: no built frame with its model kept. Build the steps first (diagram op=sequence, then "
                                             "op=step_done frame=i after each step)."));
        }
    }
    // The tiles' text: given here wins (the frames' own text stays as it is).
    const QJsonArray titles = req.value(QStringLiteral("titles")).toArray(), captions = req.value(QStringLiteral("captions")).toArray();
    for (size_t i = 0; i < rq.steps.size(); ++i) {
        if (int(i) < titles.size() && !titles.at(int(i)).toString().isEmpty()) rq.steps[i].title = titles.at(int(i)).toString().toStdString();
        if (int(i) < captions.size() && !captions.at(int(i)).toString().isEmpty()) rq.steps[i].caption = captions.at(int(i)).toString().toStdString();
    }
    if (rq.steps.size() == 1 && !title.isEmpty()) rq.steps.front().title = title.toStdString();
    if (rq.steps.size() == 1 && !caption.isEmpty()) rq.steps.front().caption = caption.toStdString();
    if (rq.steps.empty()) return dgFail(QStringLiteral("Nothing to draw."));
    // Card 42B: the style (built in or the user's, read again), the kind and its options.
    const QString styleProblems = reloadDiagramUserStyles();
    if (!styleProblems.isEmpty()) notes.push_back(styleProblems.toStdString());
    const QString styleName = req.value(QStringLiteral("style")).toString().trimmed();
    if (!styleName.isEmpty() && !dn::findDiagramStyle(styleName.toStdString())) {
        QStringList all;
        for (const dn::DiagramStyle* st : dn::allDiagramStyles()) all << QString::fromStdString(st->id);
        return dgFail(QStringLiteral("style: no style %1; the styles are %2 (the user's own are in %3).%4")
                          .arg(styleName, all.join(QStringLiteral(", ")), diagramUserStylesFolder(),
                               styleProblems.isEmpty() ? QString() : QStringLiteral(" ") + styleProblems));
    }
    rq.style = &dn::diagramStyle(styleName.toStdString());
    // Card 58A (batch46 L06): the subject's hidden edges. In the user's grammar black dashes are the step before, so by
    // default none are drawn; the storyboard's steps draw them very light grey (the corner behind each block, solid,
    // not dashed); hidden=style draws them as the style does.
    {
        const bool steps = source == u"storyboard" || (source.isEmpty() && !req.contains(QStringLiteral("groups")) && diagramStoryboardReady());
        const QString hidden = req.value(QStringLiteral("hidden")).toString(steps ? QStringLiteral("light") : QStringLiteral("none")).toLower();
        if (hidden != u"none" && hidden != u"light" && hidden != u"style")
            return dgFail(QStringLiteral("hidden is none (default: in the grammar black dashes are the step before), light (very light grey) or style (as the style draws them)."));
        rq.style = &dn::dviews::styleWithHidden(*rq.style, hidden.toStdString());
    }
    if (req.contains(QStringLiteral("kind"))) {
        const auto k = dn::diagramKindFromName(req.value(QStringLiteral("kind")).toString().toStdString());
        if (!k) return dgFail(QStringLiteral("kind is steps, exploded, program_stack or section_perspective."));
        rq.kind = *k;
    }
    const QString by = req.value(QStringLiteral("explode_by")).toString(QStringLiteral("floor")).toLower();
    if (by != u"floor" && by != u"layer" && by != u"part") return dgFail(QStringLiteral("explode_by is floor, layer or part."));
    // Card 42D: an exploded axon's floors simple (default: slab, outer walls, large parts) or full (every part).
    const QString detail = req.value(QStringLiteral("detail")).toString(QStringLiteral("simple")).toLower();
    if (detail != u"simple" && detail != u"full") return dgFail(QStringLiteral("detail is simple (each floor's slab, outer walls and large parts) or full (every part)."));
    rq.explodeDetail = detail.toStdString();
    rq.explodeBy = by.toStdString();
    if (req.contains(QStringLiteral("gap"))) rq.explodeGap = std::max(0.0, req.value(QStringLiteral("gap")).toDouble());
    if (req.contains(QStringLiteral("floor_height"))) rq.floorHeight = std::max(0.0, req.value(QStringLiteral("floor_height")).toDouble());
    if (req.contains(QStringLiteral("labels"))) rq.partLabels = req.value(QStringLiteral("labels")).toBool(true);
    rq.columns = req.value(QStringLiteral("columns")).toInt(rq.columns);  // source=music: its four in a row unless given
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    const dn::DiagramCheck check = dn::checkDiagram(sheet, &rq);
    for (const auto& n : sheet.notes) notes.push_back(n);
    QJsonObject out{{"ok", true}, {"width", sheet.width}, {"height", sheet.height}, {"checks", checkJson(check)}};
    QJsonArray tiles;
    for (size_t i = 0; i < sheet.tiles.size(); ++i) {
        const auto& t = sheet.tiles[i];
        QJsonObject roles;
        for (const auto& o : rq.steps[i].objects) {
            const QString k = o.role.empty() ? QStringLiteral("plain") : QString::fromStdString(o.role);
            roles[k] = roles.value(k).toInt() + 1;
        }
        QJsonArray legend;
        for (const auto& l : t.legend) legend.append(QString::fromStdString(l));
        tiles.append(QJsonObject{{"number", QString::fromStdString(t.number)}, {"title", QString::fromStdString(t.title)},
                                 {"caption", QString::fromStdString(t.caption)}, {"items", int(t.items.size())}, {"roles", roles}, {"legend", legend}});
    }
    out["tiles"] = tiles;
    out["style"] = QString::fromStdString(rq.style->id);
    out["kind"] = QString::fromStdString(dn::diagramKindName(sheet.kind));  // card 42B
    if (!sheet.programAreas.empty()) {
        QJsonArray areas;
        for (const auto& a : sheet.programAreas)
            areas.append(QJsonObject{{"program", QString::fromStdString(a.key)}, {"label", QString::fromStdString(a.labelZh)},
                                     {"area_m2", std::round(a.area * 10) / 10}, {"floors", a.floors}});
        out["program_areas"] = areas;
    }
    if (!sheet.partNames.empty()) {
        QJsonArray parts;
        for (const auto& n : sheet.partNames) parts.append(QString::fromStdString(n));
        out["parts"] = parts;
    }
    QJsonArray nj;
    for (const auto& n : notes) nj.append(QString::fromStdString(n));
    out["notes"] = nj;
    const QString path = req.value(QStringLiteral("export")).toString().trimmed();
    if (!path.isEmpty()) {
        const QString ext = QFileInfo(path).suffix().toLower();
        if (!QFileInfo(path).isAbsolute()) return dgFail(QStringLiteral("export: give the file's whole path (/folder/diagram.svg)."));
        if (ext != u"svg" && ext != u"pdf" && ext != u"png") return dgFail(QStringLiteral("export: the path ends in .svg, .pdf or .png."));
        QString why;
        if (!writeDiagramFile(sheet, path, &why)) return dgFail(QStringLiteral("export: %1 was not written: %2").arg(path, why));
        out["exported"] = path;
        say(QStringLiteral("[AI] ") + qtr("Diagram: %1 tiles written to %2; checks: %3", int(sheet.tiles.size()), path,
                                         check.ok() ? qtr("all good") : QString::fromStdString(check.problems.front())));
    }
    if (req.value(QStringLiteral("svg")).toBool()) out["svg"] = QString::fromStdString(dn::diagramSvg(sheet));
    if (req.value(QStringLiteral("image")).toBool(true)) {
        const double scale = std::clamp(req.value(QStringLiteral("image_scale")).toDouble(std::clamp(900.0 / std::max(1.0, sheet.width), 1.0, 2.0)), 0.25, 3.0);
        const QImage img = diagramImage(sheet, scale);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    return out;
}

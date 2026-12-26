// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32C (docs/commands/ai_native_features.md): the model as a design for MCP clients, the window's side. The core is
// core/ObjectDesign (tags, face names, where objects came from, relations) and core/History (set_history_value).
//   find_objects   {name, exact, tag(s), kind, layer, min_size, max_size, face_name, face_tag(s)}   read only
//   relations      {ids, tol}                                                                          read only
//   name_object    {id | ids, name, tags, add_tags, remove_tags, face | faces}   one undo step, Modeling permission
//   history_value  {id, key, value}                                              one undo step, Modeling permission
//   spaces         {query, room, from, level, entrance, source, gap, open_plan, geometry, ids}   read only (card 72F)
// select's name= and tag= go through dn::findObjects too (MainWindowMcp.cpp).

#include "MainWindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/NodeTools.h"  // card TOOL-IF
#include "core/History.h"
#include "core/ObjectDesign.h"
#include "core/SpaceGraph.h"  // card 72F: relations kind=spaces
#include "core/TraceryAi.h"  // card 47F: tracery_relations
#include "core/nodes/Json.h"

namespace {

QJsonObject designJson(const dn::Info& info) { return QJsonDocument::fromJson(QByteArray::fromStdString(info.json())).object(); }
QJsonObject designFail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

// A string or a list of strings.
std::vector<std::string> stringsOf(const QJsonValue& v)
{
    std::vector<std::string> out;
    if (v.isString()) {
        for (const QString& s : v.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) out.push_back(s.trimmed().toStdString());
    } else {
        for (const auto& e : v.toArray())
            if (e.isString()) out.push_back(e.toString().toStdString());
    }
    return out;
}

}  // namespace

dn::FindQuery MainWindow::findQueryOf(const QJsonObject& req)
{
    dn::FindQuery q;
    q.name = req.value(QStringLiteral("name")).toString().toStdString();
    q.exactName = req.value(QStringLiteral("exact")).toBool(false);
    q.tags = stringsOf(req.value(QStringLiteral("tag")));
    for (const std::string& t : stringsOf(req.value(QStringLiteral("tags")))) q.tags.push_back(t);
    q.kind = req.value(QStringLiteral("kind")).toString().toStdString();
    q.layer = req.value(QStringLiteral("layer")).toString().toStdString();
    if (req.value(QStringLiteral("min_size")).isDouble()) q.minSize = req.value(QStringLiteral("min_size")).toDouble();
    if (req.value(QStringLiteral("max_size")).isDouble()) q.maxSize = req.value(QStringLiteral("max_size")).toDouble();
    q.faceName = req.value(QStringLiteral("face_name")).toString().toStdString();
    q.faceTags = stringsOf(req.value(QStringLiteral("face_tag")));
    for (const std::string& t : stringsOf(req.value(QStringLiteral("face_tags")))) q.faceTags.push_back(t);
    return q;
}

QJsonObject MainWindow::mcpDesignRequest(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"find_objects") {
        const dn::FindQuery q = findQueryOf(req);
        QJsonObject r = designJson(dn::findObjectsInfo(m_doc, q, std::clamp(req.value(QStringLiteral("limit")).toInt(200), 1, 1000)));
        r["ok"] = true;
        return r;
    }
    if (cmd == u"relations") {
        std::vector<dn::ObjectId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
        const double tol = req.value(QStringLiteral("tol")).toDouble(10 * m_doc.absoluteTolerance());
        QJsonObject r = designJson(dn::relations(m_doc, ids, tol > 0 ? tol : 10 * m_doc.absoluteTolerance()));
        if (r.contains(QStringLiteral("error"))) return designFail(r.value(QStringLiteral("error")).toString());
        r["ok"] = true;
        return r;
    }
    if (cmd == u"spaces") {  // card 72F (core/SpaceGraph.h): the building as a graph of cells, faces and openings
        dn::space::DocOptions o;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) o.ids.push_back(dn::ObjectId(v.toDouble()));
        if (req.contains(QStringLiteral("id"))) o.ids.push_back(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
        o.from = req.value(QStringLiteral("source")).toString(QStringLiteral("auto")).toStdString();
        if (req.value(QStringLiteral("gap")).isDouble()) o.options.gap = req.value(QStringLiteral("gap")).toDouble();
        o.options.openPlan = req.value(QStringLiteral("open_plan")).toString(QStringLiteral("auto")).toStdString();
        if (req.contains(QStringLiteral("entrance"))) o.options.entrances = stringsOf(req.value(QStringLiteral("entrance")));
        std::string error;
        const dn::space::Graph g = dn::space::graphOf(m_doc, o, error);
        if (!error.empty()) return designFail(QStringLiteral("relations kind=spaces: %1").arg(QString::fromStdString(error)));
        dn::space::Ask ask;
        ask.query = req.value(QStringLiteral("query")).toString(QStringLiteral("summary")).toStdString();
        ask.room = req.value(QStringLiteral("room")).toString().toStdString();
        ask.from = req.value(QStringLiteral("from")).toString().toStdString();
        if (req.contains(QStringLiteral("level"))) ask.level = req.value(QStringLiteral("level")).toInt(-1);
        ask.geometry = req.value(QStringLiteral("geometry")).toBool(false);
        const dn::json::Value v = dn::space::answer(g, ask, error);
        if (!error.empty()) return designFail(QStringLiteral("relations kind=spaces: %1").arg(QString::fromStdString(error)));
        QJsonObject r = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(v))).object();
        QStringList lines;
        for (const std::string& l : dn::space::summaryLines(g)) lines << QString::fromStdString(l);
        r["text"] = lines.join(QLatin1Char('\n'));
        r["ok"] = true;
        return r;
    }
    if (cmd == u"tracery_relations") {  // card 47F (core/TraceryAi.h): tangency, symmetry and bar widths of a tracery
        std::string why;
        const dn::json::Value v = dn::tracery::relationsCall(m_doc, req.value(QStringLiteral("name")).toString().toStdString(),
                                                             req.value(QStringLiteral("tol")).toDouble(0), why,
                                                             dn::ObjectId(req.value(QStringLiteral("id")).toDouble(0)));
        if (!why.empty()) return designFail(QString::fromStdString(why));
        QJsonObject r = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(v))).object();
        r["ok"] = true;
        return r;
    }
    if (cmd == u"name_object") {
        std::vector<dn::ObjectId> ids;
        if (req.contains(QStringLiteral("id"))) ids.push_back(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
        if (ids.empty()) return designFail(QStringLiteral("name_object: give id (one object) or ids."));
        for (dn::ObjectId id : ids)
            if (!m_doc.find(id)) return designFail(QStringLiteral("name_object: no object with id %1 (get_scene lists them).").arg(qint64(id)));
        std::vector<int> faces;
        if (req.contains(QStringLiteral("face"))) faces.push_back(req.value(QStringLiteral("face")).toInt(-1));
        for (const auto& v : req.value(QStringLiteral("faces")).toArray()) faces.push_back(v.toInt(-1));
        const bool hasName = req.contains(QStringLiteral("name"));
        const bool hasTags = req.contains(QStringLiteral("tags"));
        const std::vector<std::string> setTags = stringsOf(req.value(QStringLiteral("tags")));
        const std::vector<std::string> addTags = stringsOf(req.value(QStringLiteral("add_tags")));
        const std::vector<std::string> removeTags = dn::normalTags(stringsOf(req.value(QStringLiteral("remove_tags"))));
        if (!hasName && !hasTags && addTags.empty() && removeTags.empty())
            return designFail(QStringLiteral("name_object: give name, tags, add_tags or remove_tags (and face or faces to label faces)."));
        if (!faces.empty() && ids.size() != 1) return designFail(QStringLiteral("name_object: faces are labelled on one object at a time (give id)."));
        const QString name = req.value(QStringLiteral("name")).toString().trimmed();
        auto newTags = [&](std::vector<std::string> tags) {
            if (hasTags) tags = setTags;
            for (const std::string& t : addTags) tags.push_back(t);
            tags = dn::normalTags(tags);
            std::erase_if(tags, [&](const std::string& t) { return std::find(removeTags.begin(), removeTags.end(), t) != removeTags.end(); });
            return tags;
        };
        if (!faces.empty()) {
            const dn::Object* o = m_doc.find(ids[0]);
            for (int f : faces) {
                dn::FaceLabel probe;
                if (!dn::placeFaceLabel(*o->geometry, f, probe))
                    return designFail(QStringLiteral("name_object: object %1 has no face %2 (list_faces gives its faces).").arg(qint64(ids[0])).arg(f));
            }
        }
        m_doc.beginUndo("[AI] name_object");
        bool changed = false;
        for (dn::ObjectId id : ids) {
            const dn::Object* o = m_doc.find(id);
            if (faces.empty()) {
                if (hasName) changed = m_doc.setObjectName(id, name.toStdString()) || changed;
                changed = m_doc.setObjectTags(id, newTags(o->tags)) || changed;
            } else {
                std::map<int, dn::FaceLabel> labels = o->faceLabels;
                for (int f : faces) {
                    dn::FaceLabel l = labels.count(f) ? labels[f] : dn::FaceLabel{};
                    if (hasName) l.name = name.toStdString();
                    l.tags = newTags(l.tags);
                    dn::placeFaceLabel(*o->geometry, f, l);
                    labels[f] = l;
                }
                changed = m_doc.setFaceLabels(id, labels) || changed;
            }
        }
        m_doc.endUndo();
        const QString what = ids.size() == 1 ? QString::number(qint64(ids[0])) : QStringLiteral("%1 objects").arg(ids.size());  // i18n: as is
        const QString which = faces.empty() ? QString() : QStringLiteral(" (%1 faces)").arg(faces.size());                      // i18n: as is
        say(QStringLiteral("[AI] name_object %1%2").arg(what, which));  // i18n: as is (the channel's own lines are English)
        QJsonArray rows;
        for (dn::ObjectId id : ids) {
            const dn::Object* o = m_doc.find(id);
            QJsonObject row{{"id", qint64(id)}};
            if (!o->name.empty()) row["name"] = QString::fromStdString(o->name);
            QJsonArray tags;
            for (const std::string& t : o->tags) tags.append(QString::fromStdString(t));
            if (!tags.isEmpty()) row["tags"] = tags;
            QJsonArray named;
            for (const auto& [i, l] : o->faceLabels) named.append(designJson(dn::faceLabelInfo(i, l)));
            if (!named.isEmpty()) row["named_faces"] = named;
            rows.append(row);
        }
        return {{"ok", true}, {"changed", changed}, {"objects", rows}};
    }
    if (cmd == u"history_value") {
        // Card CODEGEN: an object a code generator made runs its generator again with the value (MainWindowGenerators.cpp).
        if (auto r = generatorHistoryValue(req)) return *r;
        const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
        const QString key = req.value(QStringLiteral("key")).toString().trimmed();
        // Card TOOL-IF: a live result of a node tool takes the tool's own words: key an option's name, value as it is
        // typed ("Large", "Yes", 12, a text, a point [x, y, z]); its range is checked; the answer has what the tool
        // reports now and what it reported before.
        if (const dn::Object* obj = m_doc.find(id); obj && dn::nodetools::isLiveResult(*obj) && !key.isEmpty() && !key.startsWith(u'_')) {
            const QJsonValue val = req.value(QStringLiteral("value"));
            QString typed;
            if (val.isString()) typed = val.toString();
            else if (val.isBool()) typed = val.toBool() ? QStringLiteral("Yes") : QStringLiteral("No");
            else if (val.isDouble()) typed = QString::number(val.toDouble(), 'g', 15);
            else if (val.isArray()) {
                QStringList parts;
                for (const auto& x : val.toArray()) parts << QString::number(x.toDouble(), 'g', 15);
                typed = parts.join(u',');
            } else
                return designFail(QStringLiteral("set_history_value: give value (as the option is typed: a number, \"Large\", \"Yes\", a text)."));
            const auto before = dn::nodetools::liveReadouts(m_doc, *obj);
            m_doc.beginUndo("[AI] set_history_value");
            std::string why;
            const int n = dn::nodetools::setLiveOption(m_doc, id, key.toStdString(), typed.toStdString(), &why);
            if (n == 0) {
                m_doc.cancelUndo();
                return designFail(QStringLiteral("set_history_value: %1.").arg(QString::fromStdString(why)));
            }
            m_doc.endUndo();
            say(QStringLiteral("[AI] set_history_value %1 %2 = %3 (%4 made again)").arg(qint64(id)).arg(key, typed).arg(n));  // i18n: as is
            QJsonObject r{{"ok", true}, {"made_again", n}};
            if (!why.empty()) r["warning"] = QString::fromStdString(why);
            if (const dn::Object* now = m_doc.find(id)) {
                QJsonObject opts, reports, was;
                for (const auto& [k, v] : dn::nodetools::liveOptions(*now)) opts[QString::fromStdString(k)] = QString::fromStdString(v);
                const auto after = dn::nodetools::liveReadouts(m_doc, *now);
                for (size_t i = 0; i < after.size(); ++i) {
                    reports[QString::fromStdString(after[i].first)] = QString::fromStdString(after[i].second);
                    if (i < before.size() && before[i].second != after[i].second) was[QString::fromStdString(before[i].first)] = QString::fromStdString(before[i].second);
                }
                r["options"] = opts;
                if (!reports.isEmpty()) r["reports"] = reports;
                if (!was.isEmpty()) r["reports_before"] = was;
            }
            return r;
        }
        if (!req.value(QStringLiteral("value")).isDouble() || key.isEmpty())
            return designFail(QStringLiteral("set_history_value: give id, key (one of get_object's made_by.history.values) and value (a number)."));
        m_doc.beginUndo("[AI] set_history_value");
        std::string why;
        const int n = dn::setHistoryValue(m_doc, id, key.toStdString(), req.value(QStringLiteral("value")).toDouble(), &why);
        if (n == 0) {
            m_doc.cancelUndo();
            return designFail(QStringLiteral("set_history_value: %1.").arg(QString::fromStdString(why)));
        }
        m_doc.endUndo();
        say(QStringLiteral("[AI] set_history_value %1 %2 = %3 (%4 made again)").arg(qint64(id)).arg(key).arg(req.value(QStringLiteral("value")).toDouble()).arg(n));  // i18n: as is
        QJsonObject r{{"ok", true}, {"made_again", n}};
        if (!why.empty()) r["warning"] = QString::fromStdString(why);
        return r;
    }
    return designFail(QStringLiteral("Unknown cmd %1.").arg(cmd));
}

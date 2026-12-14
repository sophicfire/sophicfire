// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62C (docs/commands/batch62_live_modeling.md, "62C 活的参数关系"): MCP's `params` tool and relations' kept
// relations on the window's side (cmds "params" and "constraints"), over core/LiveParams.h:
//   params      op=list                                   every parameter, link and what each affects (Read Only)
//               op=define name value|expr [note] [remove] a parameter made, changed or taken away
//               op=set name value | values={...}          plain parameters set; everything reading them worked out again
//               op=drive name from points=[[x,y],...]     name driven by from through a mapping curve
//               op=link id expr modifier|history|slider|transform [axis pivot at]
//               op=unlink link | id [key]
//   constraints op=list_kept                              the kept relations and whether each holds (Read Only)
//               op=keep ids=[A,B] [relation index face_a face_b point axis]
//               op=release constraint | id
// Each change is one undo step marked [AI]; the answer names the objects it changed.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/LiveParams.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonObject infoObject(const dn::Info& info) { return QJsonDocument::fromJson(QByteArray::fromStdString(info.json())).object(); }

QJsonObject failed(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() < 3) return std::nullopt;
    return ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
}

int axisOf(const QJsonValue& v, int fallback)
{
    if (v.isDouble()) return std::clamp(v.toInt(), 0, 2);
    const QString s = v.toString().trimmed().toLower();
    return s == u"x" ? 0 : s == u"y" ? 1 : s == u"z" ? 2 : fallback;
}

}  // namespace

// The node graph's sliders: through the open editor (its graph worked out again), else the document's graph text.
void MainWindow::installLiveParamHooks()
{
    static bool done = false;
    if (done) return;
    done = true;
    dn::live::setSliderHooks(nullptr, [this](dn::Document& doc, const std::string& name, double value, std::string& why) {
        if (&doc != &m_doc || !m_nodeEditor) return dn::live::setSliderInDocument(doc, name, value, why);
        dn::json::Value values = dn::json::Value::object();
        values.set(name, dn::json::Value::number(value));
        dn::nodes::Graph trial = m_nodeEditor->graph();
        const dn::nodes::BuildResult t = dn::nodes::setParams(trial, values);
        if (!t.ok) return why = t.error, false;
        m_nodeEditor->edit(qtr("Set Parameters"), [&] { dn::nodes::setParams(m_nodeEditor->graph(), values); });
        return true;
    });
}

QJsonObject MainWindow::mcpParamsRequest(const QJsonObject& req)
{
    installLiveParamHooks();
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"list") {
        QJsonObject r = infoObject(dn::live::paramsInfo(m_doc));
        r["ok"] = true;
        return r;
    }
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    std::map<dn::ObjectId, const ON_Geometry*> before;
    for (const dn::Object& o : m_doc.objects()) before[o.id] = o.geometry.get();
    dn::live::Report rep;
    std::string why;
    bool ok = false;
    const std::string name = req.value(QStringLiteral("name")).toString().trimmed().toStdString();
    QString stepName = QStringLiteral("[AI] params %1").arg(op);
    if (!name.empty()) stepName += QLatin1Char(' ') + q(name);
    m_doc.beginUndo(stepName.toStdString());
    if (op == u"define") {
        if (req.value(QStringLiteral("remove")).toBool()) {
            ok = dn::live::removeParam(m_doc, name, &why);
        } else {
            dn::live::Param p;
            p.name = name;
            p.expr = req.value(QStringLiteral("expr")).toString().trimmed().toStdString();
            p.note = req.value(QStringLiteral("note")).toString().toStdString();
            if (p.expr.empty() && !req.value(QStringLiteral("value")).isDouble()) why = "define: give value= (a number) or expr= (an expression of other parameters)";
            else {
                p.value = req.value(QStringLiteral("value")).toDouble();
                ok = dn::live::define(m_doc, p, &why, &rep);
            }
        }
    } else if (op == u"set") {
        std::vector<std::pair<std::string, double>> values;
        if (!name.empty() && req.value(QStringLiteral("value")).isDouble()) values.emplace_back(name, req.value(QStringLiteral("value")).toDouble());
        const QJsonObject vs = req.value(QStringLiteral("values")).toObject();
        for (auto it = vs.begin(); it != vs.end(); ++it) {
            if (!it.value().isDouble()) {
                why = "set: " + it.key().toStdString() + " takes a number";
                break;
            }
            values.emplace_back(it.key().toStdString(), it.value().toDouble());
        }
        if (why.empty()) {
            if (values.empty()) why = "set: give name= and value= (or values={\"name\": number, ...})";
            else ok = dn::live::setValues(m_doc, values, &why, &rep);
        }
    } else if (op == u"drive") {
        std::vector<ON_2dPoint> curve;
        for (const auto& pv : req.value(QStringLiteral("points")).toArray()) {
            const QJsonArray p = pv.toArray();
            if (p.size() >= 2) curve.emplace_back(p.at(0).toDouble(), p.at(1).toDouble());
        }
        if (name.empty()) why = "drive: give name= (the driven parameter), from= and points=[[x, y], ...]";
        else ok = dn::live::drive(m_doc, name, req.value(QStringLiteral("from")).toString().trimmed().toStdString(), curve, &why, &rep);
    } else if (op == u"link") {
        dn::live::Target t;
        dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble(0));
        std::optional<ON_3dPoint> pivot;
        std::optional<double> at;
        if (req.contains(QStringLiteral("modifier"))) t.kind = dn::live::TargetKind::Modifier, t.key = req.value(QStringLiteral("modifier")).toString().toStdString();
        else if (req.contains(QStringLiteral("history"))) t.kind = dn::live::TargetKind::History, t.key = req.value(QStringLiteral("history")).toString().toStdString();
        else if (req.contains(QStringLiteral("slider"))) t.kind = dn::live::TargetKind::Slider, t.key = req.value(QStringLiteral("slider")).toString().toStdString();
        else if (req.contains(QStringLiteral("transform"))) {
            t.kind = dn::live::TargetKind::Transform;
            t.key = req.value(QStringLiteral("transform")).toString().toStdString();
            t.axis = axisOf(req.value(QStringLiteral("axis")), 2);
            pivot = pointOf(req.value(QStringLiteral("pivot")));
            if (req.value(QStringLiteral("at")).isDouble()) at = req.value(QStringLiteral("at")).toDouble();
        } else why = "link: give one of modifier=\"m2.Degrees\", history=\"distance\", slider=\"Name\", transform=x|y|z|rotate|scale";
        if (why.empty()) ok = dn::live::link(m_doc, id, t, req.value(QStringLiteral("expr")).toString().trimmed().toStdString(), &why, &rep, pivot, at);
    } else if (op == u"unlink") {
        std::string key;
        for (const char* k : {"modifier", "history", "slider", "transform"})
            if (req.contains(QLatin1String(k))) key = req.value(QLatin1String(k)).toString().toStdString();
        const int n = dn::live::unlink(m_doc, req.value(QStringLiteral("link")).toString().toStdString(), dn::ObjectId(req.value(QStringLiteral("id")).toDouble(0)),
                                       key, &why);
        ok = n > 0;
        if (ok) rep.notes.push_back("unlinked " + std::to_string(n));
    } else {
        why = "unknown op " + op.toStdString() + " (list, set, define, link, unlink, drive)";
    }
    if (ok) m_doc.endUndo();
    else m_doc.cancelUndo();
    for (auto* v : m_viewports) v->update();
    if (m_propertiesPanel) m_propertiesPanel->refresh();
    if (!ok) return failed(q(why));
    QJsonArray changed, notes, problems;
    for (const dn::Object& o : m_doc.objects())
        if (const auto it = before.find(o.id); it == before.end() || it->second != o.geometry.get()) changed.append(qint64(o.id));
    for (const auto& n : rep.notes) notes.append(q(n));
    for (const auto& p : rep.problems) problems.append(q(p));
    say(QStringLiteral("[AI] params %1: %2").arg(op, notes.isEmpty() ? QStringLiteral("done") : notes.at(0).toString()));  // i18n: as is
    QJsonObject r{{"ok", true}, {"changed", changed}, {"notes", notes}, {"problems", problems}, {"list", infoObject(dn::live::paramsInfo(m_doc))}};
    return r;
}

QJsonObject MainWindow::mcpConstraintsRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list_kept"));
    auto answer = [&](QJsonObject extra) {
        QJsonObject r = infoObject(dn::live::constraintsInfo(m_doc));
        for (auto it = extra.begin(); it != extra.end(); ++it) r[it.key()] = it.value();
        r["ok"] = true;
        return r;
    };
    if (op == u"list_kept") return answer({});
    std::vector<dn::ObjectId> ids;
    if (req.contains(QStringLiteral("id"))) ids.push_back(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    std::string why;
    if (op == u"release") {
        m_doc.beginUndo("[AI] relations release");
        const int n = dn::live::release(m_doc, req.value(QStringLiteral("constraint")).toString().toStdString(), ids.empty() ? 0 : ids.front(), &why);
        if (n > 0) m_doc.endUndo();
        else m_doc.cancelUndo();
        if (n == 0) return failed(q(why.empty() ? std::string("give constraint= (an id from op=list_kept) or id= (every one on that object)") : why));
        return answer({{"released", n}});
    }
    if (op != u"keep") return failed(QStringLiteral("unknown op %1 (read, keep, release, list_kept)").arg(op));
    const QString relation = req.value(QStringLiteral("relation")).toString().trimmed().toLower();
    const QString faceA = req.value(QStringLiteral("face_a")).toString().trimmed(), faceB = req.value(QStringLiteral("face_b")).toString().trimmed();
    const auto point = pointOf(req.value(QStringLiteral("point")));
    if (ids.empty() || (ids.size() < 2 && !(relation == u"aim" && point)))
        return failed(QStringLiteral("keep: ids=[A, B] (A follows B; relation=aim takes point= instead of B)"));
    for (dn::ObjectId id : ids)
        if (!m_doc.find(id)) return failed(QStringLiteral("no object %1 (get_scene lists them)").arg(qint64(id)));
    std::string kept;
    bool ok = false;
    m_doc.beginUndo("[AI] relations keep");
    if (relation == u"aim" || !faceA.isEmpty() || !faceB.isEmpty()) {
        dn::live::Constraint c;
        c.kind = relation == u"aim" ? dn::live::ConstraintKind::Aim : relation == u"coaxial" ? dn::live::ConstraintKind::Coaxial : dn::live::ConstraintKind::Mate;
        c.a = m_doc.find(ids[0])->uuid;
        if (ids.size() > 1) c.b = m_doc.find(ids[1])->uuid;
        c.faceA = faceA.toStdString();
        c.faceB = faceB.toStdString();
        if (point) c.point = *point;
        c.axis = axisOf(req.value(QStringLiteral("axis")), 0);
        ok = dn::live::keep(m_doc, c, &why, &kept);
    } else {
        ok = dn::live::keepRelation(m_doc, ids[0], ids[1], relation.toStdString(), req.value(QStringLiteral("index")).toInt(0), &why, &kept);
    }
    if (ok) m_doc.endUndo();
    else m_doc.cancelUndo();
    for (auto* v : m_viewports) v->update();
    if (!ok) return failed(q(why));
    say(QStringLiteral("[AI] relations keep: %1").arg(q(kept)));  // i18n: as is
    return answer({{"kept", q(kept)}});
}

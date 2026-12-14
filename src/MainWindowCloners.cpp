// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): MCP's `cloners` tool on the window's side (cmd
// "cloners"), and the modifiers tool on a cloner (its effectors are its layers):
//   cloners op=modes                                   every mode and effector kind with its values (Read Only)
//   cloners op=list [id]                               the cloners (or one) summed up (Read Only)
//   cloners op=clones id [from, count]                 the clones one by one: index, place, scale, turn, variant (Read Only)
//   cloners op=add sources=[ids] mode params={...} [effectors=[{type, params}]] [hide_sources] [reference] [name]
//   cloners op=set id params={...}                     the cloner's own values (Mode too)
//   cloners op=bake id [as=instances|objects]
//   modifiers op=list | types | add | set | move | toggle | remove  on a cloner's id: its effectors (layer="cloner" in set:
//                                                      its own values)
// Each change is one undo step marked [AI].
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "MainWindow.h"
#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/Cloner.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue infoJson(const dn::Info& info)
{
    const QByteArray j = QByteArray::fromStdString("[" + info.json() + "]");
    return QJsonDocument::fromJson(j).array().at(0);
}

// A JSON value as the text the setters take.
std::string valueText(const QJsonValue& v)
{
    auto number = [](double d) { return QString::number(d, 'g', 15).toStdString(); };
    if (v.isBool()) return v.toBool() ? "Yes" : "No";
    if (v.isDouble()) return number(v.toDouble());
    if (v.isString()) return v.toString().toStdString();
    if (v.isArray()) {
        std::string out;
        for (const auto& x : v.toArray()) out += (out.empty() ? "" : ",") + (x.isDouble() ? number(x.toDouble()) : x.toString().toStdString());
        return out;
    }
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("id"))) return "#" + number(o.value(QStringLiteral("id")).toDouble());
    }
    return {};
}

}  // namespace

QJsonObject MainWindow::mcpClonersRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"modes") return QJsonObject{{"ok", true}, {"kinds", infoJson(dn::clonerKindsInfo())}};
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    auto summary = [&](const dn::Object& o) {
        QJsonObject e = infoJson(dn::clonerInfo(m_doc, o, 20)).toObject();
        e["id"] = qint64(o.id);
        if (!o.name.empty()) e["name"] = q(o.name);
        return e;
    };
    auto isClonerObject = [&](dn::ObjectId i) {
        const dn::Object* o = m_doc.find(i);
        return o && dn::isCloner(*o);
    };
    if (op == u"list") {
        QJsonArray all;
        for (const dn::Object& o : m_doc.objects())
            if (dn::isCloner(o) && (!id || o.id == id)) all.append(summary(o));
        return {{"ok", true}, {"cloners", all}};
    }
    if (op == u"clones") {
        if (!isClonerObject(id)) return fail(QStringLiteral("Give the cloner's id (op=list lists them)."));
        const auto clones = dn::clonesOf(m_doc, *m_doc.find(id));
        const int from = std::max(0, req.value(QStringLiteral("from")).toInt(0));
        const int count = std::clamp(req.value(QStringLiteral("count")).toInt(200), 1, 1000);
        QJsonArray list;
        for (int i = from; clones && i < int(clones->size()) && i < from + count; ++i) list.append(infoJson(dn::cloneInfo((*clones)[size_t(i)])));
        QJsonObject out{{"ok", true}, {"id", qint64(id)}, {"total", clones ? qint64(clones->size()) : 0}, {"from", from}, {"clones", list}};
        if (clones && from + count < int(clones->size())) out["next"] = from + count;
        return out;
    }
    std::string why;
    bool ok = false;
    auto change = [&](const QString& name, const std::function<bool()>& f) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo(("[AI] cloners " + name).toStdString());
        ok = f();
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    };
    const QJsonObject params = req.value(QStringLiteral("params")).toObject();
    auto setAll = [&](dn::ClonerDef& d) {
        if (params.contains(QStringLiteral("Mode")) && !dn::setClonerParam(d, "Mode", valueText(params.value(QStringLiteral("Mode"))), &m_doc, why)) return false;
        for (auto it = params.begin(); it != params.end(); ++it)
            if (it.key() != u"Mode" && !dn::setClonerParam(d, it.key().toStdString(), valueText(it.value()), &m_doc, why)) return false;
        return true;
    };
    std::vector<std::string> problems;
    auto answer = [&](dn::ObjectId cid, const QString& note) {
        QJsonObject o{{"ok", true}, {"note", note}};
        QJsonArray cs;
        if (const dn::Object* x = m_doc.find(cid); x && dn::isCloner(*x)) cs.append(summary(*x));
        o["cloners"] = cs;
        QJsonArray p;
        for (const auto& s : problems) p.append(q(s));
        if (!p.isEmpty()) o["problems"] = p;
        return o;
    };
    if (op == u"add") {
        std::vector<dn::ObjectId> sources;
        for (const auto& v : req.value(QStringLiteral("sources")).toArray()) sources.push_back(dn::ObjectId(v.toDouble()));
        if (sources.empty()) return fail(QStringLiteral("add: sources=[ids] the objects to clone (several: variants)."));
        const QString modeText = req.value(QStringLiteral("mode")).toString(params.value(QStringLiteral("Mode")).toString(QStringLiteral("Grid")));
        const auto mode = dn::clonerModeNamed(modeText.toStdString());
        if (!mode) return fail(QStringLiteral("Unknown mode \"%1\" (Linear, Radial, Grid, Honeycomb, Curve, Surface, Object; op=modes).").arg(modeText));
        dn::ClonerDef d = dn::defaultCloner(*mode);
        if (const dn::Object* first = m_doc.find(sources.front()))
            if (dn::ModParam* o = d.param("Origin")) o->point = dn::sourceAnchor(*first->geometry, &m_doc);
        if (!setAll(d)) return fail(q(why));
        d.mode = *mode;
        for (const auto& ev : req.value(QStringLiteral("effectors")).toArray()) {
            const QJsonObject e = ev.toObject();
            const auto kind = dn::effectorKindNamed(e.value(QStringLiteral("type")).toString().toStdString());
            if (!kind) return fail(QStringLiteral("effectors: unknown type \"%1\" (Random, Index, Field, Aim, Push, Snap).").arg(e.value(QStringLiteral("type")).toString()));
            dn::Effector x = dn::defaultEffector(*kind);
            x.id = "e" + std::to_string(d.nextId++);
            const QJsonObject ep = e.value(QStringLiteral("params")).toObject();
            for (auto it = ep.begin(); it != ep.end(); ++it)
                if (!dn::setEffectorParam(x, it.key().toStdString(), valueText(it.value()), &m_doc, why)) return fail(q(why));
            d.effectors.push_back(x);
        }
        dn::ObjectId made = 0;
        change(QStringLiteral("add"), [&] {
            made = dn::addCloner(m_doc, d, sources, req.value(QStringLiteral("hide_sources")).toBool(true), req.value(QStringLiteral("reference")).toBool(false), &why,
                                 req.value(QStringLiteral("name")).toString(QStringLiteral("Cloner")).toStdString());
            return made != 0;
        });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] Cloner Mode=%1: object %2").arg(q(dn::clonerModeName(*mode))).arg(qint64(made)));  // i18n: as is
        return answer(made, QStringLiteral("Cloner %1 added. Add effectors with modifiers op=add id=%1 type=Random|Index|Field|Aim|Push|Snap.").arg(qint64(made)));
    }
    if (!isClonerObject(id)) return fail(QStringLiteral("Give the cloner's id (op=list lists them)."));
    if (op == u"set") {
        if (params.isEmpty()) return fail(QStringLiteral("set: params={\"Name\": value, ...} (op=modes gives each mode's names)."));
        dn::ClonerDef d = *dn::clonerOf(*m_doc.find(id)->geometry);
        if (!setAll(d)) return fail(q(why));
        change(QStringLiteral("set"), [&] { return dn::setCloner(m_doc, id, d, &why, &problems); });
        if (!ok) return fail(q(why));
        return answer(id, QStringLiteral("Cloner %1 changed: %2.").arg(qint64(id)).arg(q(dn::clonerText(d))));
    }
    if (op == u"bake") {
        const bool objects = req.value(QStringLiteral("as")).toString(QStringLiteral("instances")).startsWith(QStringLiteral("obj"), Qt::CaseInsensitive);
        std::vector<dn::ObjectId> made;
        change(QStringLiteral("bake"), [&] {
            made = dn::bakeCloner(m_doc, id, objects, &why);
            return !made.empty();
        });
        if (!ok) return fail(q(why.empty() ? std::string("nothing to bake (no clone is shown)") : why));
        QJsonArray ids;
        for (dn::ObjectId m : made) ids.append(qint64(m));
        say(QStringLiteral("[AI] BakeCloner: %1 %2").arg(made.size()).arg(objects ? QStringLiteral("objects") : QStringLiteral("block instances")));  // i18n: as is
        return {{"ok", true}, {"note", QStringLiteral("Baked: %1 %2 in place of the clones (the cloner is gone).").arg(made.size()).arg(objects ? QStringLiteral("objects") : QStringLiteral("block instances"))},
                {"made", ids}};
    }
    return fail(QStringLiteral("Unknown op %1 (modes, list, clones, add, set, bake).").arg(op));
}

QJsonObject MainWindow::mcpClonerEffectorsRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    if (op == u"types") return QJsonObject{{"ok", true}, {"types", infoJson(dn::clonerKindsInfo()).toObject().value(QStringLiteral("effectors"))}};
    std::vector<std::string> problems;
    auto state = [&](QJsonObject o) {
        o["ok"] = true;
        QJsonObject e = infoJson(dn::effectorsInfo(m_doc, *m_doc.find(id))).toObject();
        e["id"] = qint64(id);
        o["objects"] = QJsonArray{e};
        QJsonArray p;
        for (const auto& s : problems) p.append(q(s));
        if (!p.isEmpty()) o["problems"] = p;
        return o;
    };
    if (op == u"list") return state({});
    std::string why;
    bool ok = false;
    auto change = [&](const QString& name, const std::function<bool()>& f) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo(("[AI] modifiers " + name).toStdString());
        ok = f();
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    };
    dn::ClonerDef d = *dn::clonerOf(*m_doc.find(id)->geometry);
    const QJsonObject params = req.value(QStringLiteral("params")).toObject();
    const QString layerText = req.value(QStringLiteral("layer")).isDouble() ? QString::number(req.value(QStringLiteral("layer")).toInt())
                                                                             : req.value(QStringLiteral("layer")).toString();
    QString added;
    if (op == u"add") {
        const std::string type = req.value(QStringLiteral("type")).toString().toStdString();
        const auto kind = dn::effectorKindNamed(type);
        if (!kind) return fail(QStringLiteral("Unknown effector \"%1\" on a cloner (Random, Index, Field, Aim, Push, Snap; op=types).").arg(q(type)));
        dn::Effector e = dn::defaultEffector(*kind);
        e.id = "e" + std::to_string(d.nextId++);
        for (auto it = params.begin(); it != params.end(); ++it)
            if (!dn::setEffectorParam(e, it.key().toStdString(), valueText(it.value()), &m_doc, why)) return fail(q(why));
        const int at = std::clamp(req.value(QStringLiteral("at")).toInt(int(d.effectors.size())), 0, int(d.effectors.size()));
        d.effectors.insert(d.effectors.begin() + at, e);
        added = QStringLiteral("%1 on %2").arg(q(e.id)).arg(qint64(id));
    } else if (op == u"set" && (layerText.isEmpty() || layerText.compare(QStringLiteral("cloner"), Qt::CaseInsensitive) == 0)) {
        if (params.isEmpty()) return fail(QStringLiteral("set: params={\"Name\": value, ...}."));
        if (params.contains(QStringLiteral("Mode")) && !dn::setClonerParam(d, "Mode", valueText(params.value(QStringLiteral("Mode"))), &m_doc, why)) return fail(q(why));
        for (auto it = params.begin(); it != params.end(); ++it)
            if (it.key() != u"Mode" && !dn::setClonerParam(d, it.key().toStdString(), valueText(it.value()), &m_doc, why)) return fail(q(why));
    } else {
        const int i = dn::effectorIndex(d, layerText.toStdString());
        if (i < 0) return fail(QStringLiteral("Give layer= (an effector's id such as \"e2\", an index, a kind only one has, or \"cloner\" for its own values); op=list lists them."));
        if (op == u"set") {
            if (params.isEmpty()) return fail(QStringLiteral("set: params={\"Name\": value, ...} (op=types gives each kind's names)."));
            for (auto it = params.begin(); it != params.end(); ++it)
                if (!dn::setEffectorParam(d.effectors[size_t(i)], it.key().toStdString(), valueText(it.value()), &m_doc, why)) return fail(q(why));
        } else if (op == u"toggle") {
            auto& e = d.effectors[size_t(i)];
            e.enabled = req.contains(QStringLiteral("on")) ? req.value(QStringLiteral("on")).toBool() : !e.enabled;
        } else if (op == u"move") {
            if (!req.contains(QStringLiteral("to"))) return fail(QStringLiteral("move: to= the new place (0 works first)."));
            const int to = std::clamp(req.value(QStringLiteral("to")).toInt(), 0, int(d.effectors.size()) - 1);
            const dn::Effector e = d.effectors[size_t(i)];
            d.effectors.erase(d.effectors.begin() + i);
            d.effectors.insert(d.effectors.begin() + to, e);
        } else if (op == u"remove") {
            d.effectors.erase(d.effectors.begin() + i);
        } else {
            return fail(QStringLiteral("On a cloner, modifiers does list, types, add, set, move, toggle, remove (cloners op=bake bakes it)."));
        }
    }
    change(op, [&] { return dn::setCloner(m_doc, id, d, &why, &problems); });
    if (!ok) return fail(q(why));
    if (!added.isEmpty()) say(QStringLiteral("[AI] EditCloner Add: %1").arg(added));  // i18n: as is
    QJsonObject o;
    if (!added.isEmpty()) o["added"] = added;
    return state(o);
}

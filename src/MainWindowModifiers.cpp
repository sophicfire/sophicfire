// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A (docs/commands/batch62_live_modeling.md): MCP's `modifiers` tool on the window's side (cmd "modifiers"), the
// modifier stack (core/Modifiers.h) of one object:
//   op=list     id                                  the stack (Read Only)
//   op=types                                        every modifier type and its parameters (Read Only)
//   op=add      id | ids, type, params={...}, at    a layer added (defaults suit the object; params override them)
//   op=set      id, layer, params={...}             a layer's values (the stack works out again from that layer)
//   op=move     id, layer, to                       moved to place `to` (0 is applied first)
//   op=toggle   id, layer [, on]                    turned on or off (no `on`: flipped)
//   op=remove   id, layer
//   op=collapse id [, layer]                        that layer and those before it baked into the base; no layer: all
//   op=edit_base id, on                             the base shown and edited (on), or the stack worked out again (off)
//   op=cutters  [id | ids]                          card DCUT-LIST: the DrawCut cutters of these objects, or all (Read Only)
// Each change is one undo step marked [AI]. Values in params are numbers, true/false, [x,y,z], lists of points, "#id"
// (a curve's or surface's object) or text, by the parameter's name (op=types lists them).
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "Language.h"
#include "MainWindow.h"
#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/Cloner.h"  // card 62E: a cloner's effectors are its layers
#include "core/DrawCut.h"  // card DCUT-LIST: op=cutters
#include "core/LiveParams.h"  // card 62C: MorphBlend between design options
#include "core/Modifiers.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue infoJson(const dn::Info& info)
{
    const QByteArray j = QByteArray::fromStdString("[" + info.json() + "]");
    return QJsonDocument::fromJson(j).array().at(0);
}

// A JSON value as the text setParam takes.
std::string valueText(const QJsonValue& v)
{
    auto number = [](double d) { return QString::number(d, 'g', 15).toStdString(); };
    if (v.isBool()) return v.toBool() ? "Yes" : "No";
    if (v.isDouble()) return number(v.toDouble());
    if (v.isString()) return v.toString().toStdString();
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (!a.isEmpty() && a.at(0).isArray()) {  // points
            std::string out;
            for (const auto& p : a) out += (out.empty() ? "" : ";") + valueText(p);
            return out;
        }
        std::string out;
        for (const auto& x : a) out += (out.empty() ? "" : ",") + (x.isDouble() ? number(x.toDouble()) : x.toString().toStdString());
        return out;
    }
    if (v.isObject()) {  // {"id": 12}: an object's geometry
        const QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("id"))) return "#" + number(o.value(QStringLiteral("id")).toDouble());
    }
    return {};
}

}  // namespace

QJsonObject MainWindow::mcpModifiersRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    // Card 62E: on a cloner, the layers are its effectors (MainWindowCloners.cpp).
    if (req.contains(QStringLiteral("id")) && !req.contains(QStringLiteral("ids")))
        if (const dn::Object* c = m_doc.find(dn::ObjectId(req.value(QStringLiteral("id")).toDouble())); c && dn::isCloner(*c)) return mcpClonerEffectorsRequest(req);
    if (op == u"types") return QJsonObject{{"ok", true}, {"types", infoJson(dn::modifierKindsInfo())}};
    std::vector<dn::ObjectId> ids;
    if (req.contains(QStringLiteral("id"))) ids.push_back(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    if (op == u"cutters") {  // card DCUT-LIST: the DrawCut cutters (of these objects, or all), as the panel's list
        for (dn::ObjectId i : ids)
            if (!m_doc.find(i)) return fail(QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(i)));
        return QJsonObject{{"ok", true}, {"cutters", infoJson(dn::cutterRowsInfo(m_doc, ids))}};
    }
    if (ids.empty()) return fail(QStringLiteral("Give the object's id (get_scene lists them)."));
    for (dn::ObjectId id : ids)
        if (!m_doc.find(id)) return fail(QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));
    if (ids.size() > 1 && op != u"add") return fail(QStringLiteral("%1 works on one object at a time (id=).").arg(op));
    const dn::ObjectId id = ids.front();
    auto state = [&](QJsonObject o, const std::vector<std::string>& problems = {}) {
        o["ok"] = true;
        QJsonArray objs;
        for (dn::ObjectId i : ids)
            if (const dn::Object* x = m_doc.find(i)) {
                QJsonObject e = infoJson(dn::modifiersInfo(*x, &m_doc)).toObject();
                e["id"] = qint64(i);
                objs.append(e);
            }
        o["objects"] = objs;
        if (!problems.empty()) {
            QJsonArray p;
            for (const auto& s : problems) p.append(q(s));
            o["problems"] = p;
        }
        return o;
    };
    if (op == u"list") return state({});
    const dn::Object* o = m_doc.find(id);
    const QString layerText = req.value(QStringLiteral("layer")).isDouble() ? QString::number(req.value(QStringLiteral("layer")).toInt())
                                                                             : req.value(QStringLiteral("layer")).toString();
    auto layerOf = [&](const dn::ModifierStack& s) { return dn::layerIndex(s, layerText.toStdString()); };
    std::vector<std::string> problems;
    QStringList optionNotes;  // card 62F: what MorphBlend Option= gave
    std::string why;
    bool ok = false;
    // One undo step; the panel and the viewports follow.
    auto change = [&](const QString& name, const std::function<bool()>& f) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo(("[AI] modifiers " + name).toStdString());
        ok = f();
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    };
    const QJsonObject params = req.value(QStringLiteral("params")).toObject();
    auto setAll = [&](dn::Modifier& m) {
        for (auto it = params.begin(); it != params.end(); ++it)
            if (!dn::setParam(m, it.key().toStdString(), valueText(it.value()), &m_doc, why)) return false;
        return true;
    };
    if (op == u"add") {
        const std::string type = req.value(QStringLiteral("type")).toString().toStdString();
        const auto kind = dn::modifierKindNamed(type);
        if (!kind) return fail(QStringLiteral("Unknown type \"%1\" (op=types lists them).").arg(q(type)));
        QStringList added;
        change(QStringLiteral("add"), [&] {
            for (dn::ObjectId i : ids) {
                const dn::Object* x = m_doc.find(i);
                auto s = dn::stackOf(m_doc, *x);
                const auto input = dn::evaluateStack(*s, m_doc.absoluteTolerance(), true).geometry;  // placed (62B)
                dn::Modifier m = dn::defaultModifier(*kind, input ? *input : *x->geometry, activeViewport() ? activeViewport()->cplane() : ON_Plane::World_xy);
                m.id = "m" + std::to_string(s->nextId++);
                dn::followBaseHeight(m, *s);  // card 77J (62B): a reference copy's own Bend or Twist follows its base's height
                // Card MOD-EDGES: edges picked on the object (select_parts) are a new Fillet's or Chamfer's edges.
                if (dn::layerNeedsParts(m) && !params.contains(QStringLiteral("Edges")))
                    if (const std::string picked = dn::pickedEdgeNames(m_doc, *s, i); !picked.empty()) m.param("Edges")->text = picked;
                // Card 62C: MorphBlend toward the same place in another design option (Option="Group/B", no Target).
                if (*kind == dn::ModKind::MorphBlend && params.contains(QStringLiteral("Option")) && !params.contains(QStringLiteral("Target"))) {
                    const dn::ObjectId t = dn::live::optionCounterpart(m_doc, i, params.value(QStringLiteral("Option")).toString().toStdString(), &why);
                    if (!t || !dn::setParam(m, "Target", "#" + std::to_string(t), &m_doc, why)) return false;
                    // Card 62F (scoring): say which object the option gave (matched by its place in document order).
                    optionNotes << q("MorphBlend's Target is object " + std::to_string(t) + ", the one in the same place (document order) in " +
                                       params.value(QStringLiteral("Option")).toString().toStdString() + "; its shape is kept in the layer");
                }
                if (!setAll(m)) return false;
                int at = req.value(QStringLiteral("at")).toInt(int(s->layers.size()));
                at = std::clamp(at, 0, int(s->layers.size()));
                s->layers.insert(s->layers.begin() + at, m);
                s->cache.resize(s->layers.size() - 1);
                s->cache.insert(s->cache.begin() + at, {});
                for (size_t k = size_t(at); k < s->cache.size(); ++k) s->cache[k] = {};
                std::vector<std::string> p;
                if (!dn::applyStack(m_doc, i, s, &why, &p)) return false;
                problems.insert(problems.end(), p.begin(), p.end());
                added << QStringLiteral("%1 on %2").arg(q(m.id)).arg(qint64(i));
            }
            return true;
        });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] AddModifier %1: %2").arg(q(dn::modifierKindName(*kind)), added.join(QStringLiteral(", "))));  // i18n: as is
        QJsonObject addedState{{"added", added.join(QStringLiteral(", "))}};
        if (!optionNotes.isEmpty()) addedState["note"] = optionNotes.join(QLatin1Char('\n'));
        return state(addedState, problems);
    }
    if (!o->modifiers && op != u"list")
        return fail(QStringLiteral("Object %1 has no modifiers (op=add adds one).").arg(qint64(id)));
    if (op == u"edit_base") {
        const bool on = req.value(QStringLiteral("on")).toBool(true);
        change(QStringLiteral("edit_base"), [&] { return dn::setEditingBase(m_doc, id, on, &why); });
        if (!ok) return fail(q(why));
        return state({{"note", on ? QStringLiteral("The object shows its base now: change it with commands (they change the base), then op=edit_base on=false.")
                                  : QStringLiteral("The stack was worked out on the base again.")}});
    }
    if (op == u"collapse") {
        int upTo = -1;
        if (!layerText.isEmpty()) {
            upTo = layerOf(*o->modifiers);
            if (upTo < 0) return fail(QStringLiteral("No layer %1 (op=list lists them).").arg(layerText));
        }
        change(QStringLiteral("collapse"), [&] { return dn::collapseStack(m_doc, id, upTo, &why); });
        if (!ok) return fail(q(why));
        return state({{"note", m_doc.find(id)->modifiers ? QStringLiteral("Baked into the base up to %1.").arg(layerText)
                                                         : QStringLiteral("The whole stack baked: an ordinary object now.")}});
    }
    const int i = layerOf(*o->modifiers);
    if (i < 0) return fail(QStringLiteral("Give layer= (an id such as \"m2\", an index, or a type only one layer has); op=list lists them."));
    const dn::ModifierStack& old = *o->modifiers;
    std::shared_ptr<dn::ModifierStack> s;
    if (op == u"set") {
        if (params.isEmpty()) return fail(QStringLiteral("set: params={\"Name\": value, ...} (op=types gives each type's names)."));
        s = dn::editedCopy(old, size_t(i));
        if (!setAll(s->layers[size_t(i)])) return fail(q(why));
    } else if (op == u"toggle") {
        s = dn::editedCopy(old, size_t(i));
        auto& m = s->layers[size_t(i)];
        m.enabled = req.contains(QStringLiteral("on")) ? req.value(QStringLiteral("on")).toBool() : !m.enabled;
    } else if (op == u"move") {
        if (!req.contains(QStringLiteral("to"))) return fail(QStringLiteral("move: to= the new place (0 is applied first)."));
        const int to = std::clamp(req.value(QStringLiteral("to")).toInt(), 0, int(old.layers.size()) - 1);
        s = dn::editedCopy(old, size_t(std::min(i, to)));
        dn::Modifier m = s->layers[size_t(i)];
        s->layers.erase(s->layers.begin() + i);
        s->layers.insert(s->layers.begin() + to, m);
    } else if (op == u"remove") {
        s = dn::editedCopy(old, size_t(i));
        s->layers.erase(s->layers.begin() + i);
        s->cache.erase(s->cache.begin() + i);
    } else {
        return fail(QStringLiteral("Unknown op %1 (list, types, add, set, move, toggle, remove, collapse, edit_base).").arg(op));
    }
    change(op, [&] { return dn::applyStack(m_doc, id, s, &why, &problems); });
    if (!ok) return fail(q(why));
    return state({}, problems);
}

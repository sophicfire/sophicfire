// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Faces and edges by index through the control channel (batch 27A, docs/commands/mcp_ai_modeling.md), for the MCP tools
// select_parts, send_input part= and push_face. The work is core/PartsByIndex; this side says what was done and answers.
//   parts      {id, faces | edges, mode}        the picked faces or edges set, as Ctrl+Shift clicks
//   part       {id, face | edge}                the waiting command given that face or edge
//   push_face  {id, faces, distance, boolean}   the gumball's push by a distance, one undo step
//   give_object {id, end}                        batch 28A: the waiting command given that object, as a click on it
//   part {id, feature}                           batch 32B: the waiting command given a feature's faces or edges
//                                                (core/Features, list_features' numbers)
// Batch 29C (docs/commands/mcp_ai_round3.md): parts and part also take a mesh's or SubD's faces, edges and vertices
// (core/MeshSubDParts): a SubD's picked as Ctrl+Shift picks them, a mesh's given to the command waiting for them.
// Card 39H3 (docs/commands/batch39_plan.md): plane= and loop= (McpPartsFilters.h), made into where= keys.
// The answers are English, for the AI client (as the channel's other answers).
#include "MainWindow.h"
#include "McpPartsFilters.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "Language.h"
#include "ViewportWidget.h"
#include "core/BrepWhere.h"
#include "core/Features.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectDesign.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"

namespace {

QJsonObject partsFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

std::vector<int> indicesOf(const QJsonValue& v)
{
    std::vector<int> out;
    for (const auto& i : v.toArray()) out.push_back(i.isDouble() ? int(i.toDouble()) : -1);
    return out;
}

QJsonArray partsJson(const std::vector<std::pair<dn::ObjectId, int>>& parts)
{
    QJsonArray out;
    for (const auto& [id, i] : parts) out.append(QJsonObject{{"id", qint64(id)}, {"index", i}});
    return out;
}

// Card 60A: a polysurface's picked faces or edges with their names.
QJsonArray partsJson(const dn::Document& doc, const std::vector<std::pair<dn::ObjectId, int>>& parts, bool faces)
{
    QJsonArray out;
    std::map<dn::ObjectId, std::pair<std::shared_ptr<const dn::PartNames>, std::vector<dn::EdgeName>>> names;
    for (const auto& [id, i] : parts) {
        QJsonObject row{{"id", qint64(id)}, {"index", i}};
        auto it = names.find(id);
        if (it == names.end()) {
            std::pair<std::shared_ptr<const dn::PartNames>, std::vector<dn::EdgeName>> n;
            if (const dn::Object* o = doc.find(id)) {
                n.first = dn::partNamesOf(*o, doc.absoluteTolerance());
                std::unique_ptr<ON_Brep> holder;
                if (n.first && !faces)
                    if (const ON_Brep* b = dn::polysurfaceOf(*o, holder)) n.second = dn::edgeNames(*b, *n.first);
            }
            it = names.emplace(id, std::move(n)).first;
        }
        if (faces && it->second.first && i >= 0 && i < int(it->second.first->faces.size()))
            row["name"] = QString::fromStdString(it->second.first->faces[size_t(i)].alias);
        if (!faces && i >= 0 && i < int(it->second.second.size())) row["name"] = QString::fromStdString(it->second.second[size_t(i)].alias);
        out.append(row);
    }
    return out;
}

QJsonArray pointJson(const ON_3dPoint& p) { return {dn::sig6(p.x), dn::sig6(p.y), dn::sig6(p.z)}; }

dn::json::Value coreJson(const QJsonValue& v)
{
    auto parsed = dn::json::parse(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString());
    if (!parsed || !parsed->isArray() || parsed->items.empty()) return {};
    return parsed->items[0];
}

}  // namespace

std::optional<QJsonObject> mcpPlaneLoop(const dn::Document& doc, const QJsonObject& req, QString& why, QString& note)
{
    QJsonObject out = req;
    out.remove(QStringLiteral("plane"));
    out.remove(QStringLiteral("loop"));
    const dn::Object* o = doc.find(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
    if (!o) {
        why = QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(req.value(QStringLiteral("id")).toDouble()));
        return std::nullopt;
    }
    if (req.contains(QStringLiteral("where")) && !req.value(QStringLiteral("where")).isObject()) {
        why = QStringLiteral("where is an object of conditions, e.g. {\"z\": 0}.");
        return std::nullopt;
    }
    std::unique_ptr<ON_Brep> holder;
    const bool partsNet = dn::hasMeshSubDParts(*o->geometry);
    const ON_Brep* b = partsNet ? nullptr : dn::polysurfaceOf(*o, holder);
    if (!partsNet && !b) {
        why = QStringLiteral("plane= and loop= pick a polysurface's, SubD's or mesh's parts (object %1 is none of them).").arg(qint64(o->id));
        return std::nullopt;
    }
    QJsonObject where = req.value(QStringLiteral("where")).toObject();
    if (req.contains(QStringLiteral("plane"))) {
        const QJsonObject p = req.value(QStringLiteral("plane")).toObject();
        const QString form = QStringLiteral("plane is {\"z\": 30} (or x, y) or {\"origin\": [x, y, z], \"normal\": [x, y, z]}, with \"tol\" "
                                            "(how near counts) if wanted.");
        for (const char* k : {"x", "y", "z", "plane"})
            if (where.contains(QLatin1String(k))) {
                why = QStringLiteral("Give the plane once: plane= or where's %1, not both.").arg(QLatin1String(k));
                return std::nullopt;
            }
        int axes = 0;
        for (const char* k : {"x", "y", "z"})
            if (p.contains(QLatin1String(k))) {
                const QString level = p.value(QLatin1String(k)).toString();  // card 39J3: "max" / "min" on a polysurface
                if (!p.value(QLatin1String(k)).isDouble() && !(b && (level == u"max" || level == u"min"))) {
                    why = form;
                    return std::nullopt;
                }
                where[QLatin1String(k)] = p.value(QLatin1String(k));
                ++axes;
            }
        const QJsonValue origin = p.contains(QStringLiteral("origin")) ? p.value(QStringLiteral("origin")) : p.value(QStringLiteral("point"));
        const bool general = origin.isArray() && p.value(QStringLiteral("normal")).isArray();
        if (axes + (general ? 1 : 0) != 1) {
            why = form;
            return std::nullopt;
        }
        if (general) where[QStringLiteral("plane")] = QJsonObject{{"origin", origin}, {"normal", p.value(QStringLiteral("normal"))}};
        if (p.contains(QStringLiteral("tol"))) where[QStringLiteral("tol")] = p.value(QStringLiteral("tol"));
    }
    if (req.contains(QStringLiteral("loop"))) {
        const QJsonValue l = req.value(QStringLiteral("loop"));
        if (where.contains(QStringLiteral("loop"))) {
            why = QStringLiteral("Give loop once: loop= or where's loop, not both.");
            return std::nullopt;
        }
        if (b) {
            std::string w, says;
            if (!dn::brepLoopEdges(*b, coreJson(l), &w, &says)) {
                why = QString::fromStdString(w);
                return std::nullopt;
            }
            note = QString::fromStdString(says);
            where[QStringLiteral("loop")] = l;
        } else {
            // A SubD's or mesh's: the edge loop through the edge (as where's loop).
            const QJsonValue e = l.isObject() ? l.toObject().value(QStringLiteral("edge")) : l;
            if (!e.isDouble() || (l.isObject() && l.toObject().size() > 1)) {
                why = QStringLiteral("For a SubD or a mesh, loop is an edge index (or {\"edge\": e}): the edge loop through it; face= and tangent= are a polysurface's.");
                return std::nullopt;
            }
            where[QStringLiteral("loop")] = e;
        }
        bool listed = false;
        for (const char* k : {"faces", "edges", "vertices", "kind"}) listed = listed || req.contains(QLatin1String(k));
        if (!listed) out[QStringLiteral("kind")] = QStringLiteral("edges");
    }
    out[QStringLiteral("where")] = where;
    return out;
}

std::optional<QJsonObject> mcpResolvePartNames(const dn::Document& doc, const QJsonObject& req, QString& why, QStringList& said)
{
    static const char* const lists[] = {"faces", "edges", "vertices", "names"};
    static const char* const ones[] = {"face", "edge", "vertex"};
    auto named = [](const QJsonValue& v) {
        if (v.isString()) return true;
        for (const auto& x : v.toArray())
            if (x.isString()) return true;
        return false;
    };
    bool any = false;
    for (const char* k : lists) any = any || named(req.value(QLatin1String(k)));
    for (const char* k : ones) any = any || named(req.value(QLatin1String(k)));
    if (!any) return req;
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    const dn::Object* o = doc.find(id);
    if (!o) {
        why = QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id));
        return std::nullopt;
    }
    QJsonObject out = req;
    const auto* subd = ON_SubD::Cast(o->geometry.get());
    const bool mesh = ON_Mesh::Cast(o->geometry.get()) != nullptr;
    // A key's parts: faces (2), edges (1), vertices (0); names: what the listing lists (cmd faces / edges / vertices).
    auto kindOf = [&](const QString& key) {
        if (key.startsWith(u"face")) return 2;
        if (key.startsWith(u"edge")) return 1;
        if (key.startsWith(u"vert")) return 0;
        const QString cmd = req.value(QStringLiteral("cmd")).toString();
        return cmd == u"edges" ? 1 : cmd == u"vertices" ? 0 : 2;
    };
    auto resolve = [&](const QString& key, const QJsonArray& items) -> std::optional<QJsonArray> {
        const int kind = kindOf(key);
        QJsonArray r;
        if (mesh) {
            for (const auto& x : items) {
                if (x.isString() && !x.toString().trimmed().isEmpty() && !x.toString().trimmed().front().isDigit()) {
                    why = QStringLiteral("A mesh's parts have no lasting names (most mesh edits number them again): give indices (list_faces / list_edges / list_vertices).");
                    return std::nullopt;
                }
                r.append(x.isString() ? QJsonValue(x.toString().trimmed().toInt()) : x);
            }
            return r;
        }
        if (subd) {
            for (const auto& x : items) {
                if (!x.isString()) {
                    r.append(x);
                    continue;
                }
                std::string w;
                const auto i = dn::resolveSubDPart(*subd, kind, x.toString().toStdString(), w);
                if (!i) {
                    why = QString::fromStdString(w);
                    return std::nullopt;
                }
                r.append(*i);
            }
            return r;
        }
        if (kind == 0) {
            why = QStringLiteral("vertices are a mesh's or SubD's; object %1 is a polysurface (its corners are its edges' ends).").arg(qint64(id));
            return std::nullopt;
        }
        std::vector<dn::PartRef> refs;
        for (const auto& x : items) {
            if (x.isString()) refs.emplace_back(x.toString().toStdString());
            else refs.emplace_back(x.isDouble() ? x.toInt() : -1);
        }
        std::string w;
        std::vector<std::string> lines;
        const std::vector<int> idx = dn::resolveParts(doc, *o, kind == 2, refs, w, &lines);
        if (!w.empty()) {
            why = QString::fromStdString(w);
            return std::nullopt;
        }
        for (const std::string& l : lines) said << QString::fromStdString(l);
        for (int i : idx) r.append(i);
        return r;
    };
    for (const char* k : lists) {
        const QString key = QLatin1String(k);
        const QJsonValue v = req.value(key);
        if (!named(v)) continue;
        const auto r = resolve(key, v.isArray() ? v.toArray() : QJsonArray{v});
        if (!r) return std::nullopt;
        out[key] = *r;
    }
    for (const char* k : ones) {
        const QString key = QLatin1String(k);
        const QJsonValue v = req.value(key);
        if (!v.isString()) continue;
        const auto r = resolve(key, QJsonArray{v});
        if (!r) return std::nullopt;
        out[key] = r->at(0);
    }
    return out;
}

void MainWindow::clearPickedParts()
{
    if (!m_doc.faceParts().empty()) m_doc.setFaceParts({});
    if (!m_doc.edgeParts().empty()) m_doc.setEdgeParts({});
    if (!m_doc.meshFaceParts().empty()) m_doc.setMeshFaceParts({});
    m_doc.clearPointSelection();  // a SubD's picked parts and picked control points
    updateGumball();
}

QJsonObject mcpLostFaceNames(const dn::Document& doc)
{
    QJsonArray lost;
    for (const auto& l : dn::lostFaceNames(doc))
        lost.append(QJsonObject{{"serial", qint64(l.serial)}, {"id", qint64(l.id)}, {"what", QString::fromStdString(l.what)}, {"step", QString::fromStdString(l.step)}});
    return {{"serial", qint64(dn::lostFaceNameSerial())}, {"lost", lost}};
}

QJsonObject MainWindow::mcpPartsRequest(const QJsonObject& req, const QString& cmd)
{
    // Card 60A: parts given by name made into indices first (core/PartNames.h); the answer says which each name was.
    {
        QString why;
        QStringList said;
        const auto byIndex = mcpResolvePartNames(m_doc, req, why, said);
        if (!byIndex) return partsFail(why);
        if (*byIndex != req) {
            QJsonObject r = mcpPartsRequest(*byIndex, cmd);
            if (r.value(QStringLiteral("ok")).toBool() && !said.isEmpty()) r["named"] = said.join(QStringLiteral("; "));
            return r;
        }
    }
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    // Card 39H3: plane= and loop= are where= keys (McpPartsFilters.h); the answer says how many and which loop.
    if (cmd == u"parts" && (req.contains(QStringLiteral("plane")) || req.contains(QStringLiteral("loop")))) {
        QString why, loopSaid;
        const auto merged = mcpPlaneLoop(m_doc, req, why, loopSaid);
        if (!merged) return partsFail(why);
        QJsonObject r = mcpPartsRequest(*merged, cmd);
        if (r.value(QStringLiteral("ok")).toBool() && !loopSaid.isEmpty())
            r["note"] = QStringLiteral("Loop: %1. ").arg(loopSaid) + r.value(QStringLiteral("note")).toString();
        return r;
    }
    const QString note = QString::fromLatin1(dn::kPartsIndexNote);
    // Batch 29C (docs/commands/mcp_ai_round3.md): a mesh's or SubD's faces, edges and vertices by index.
    const dn::Object* meshOrSubD = m_doc.find(id);
    if (meshOrSubD && !dn::hasMeshSubDParts(*meshOrSubD->geometry)) meshOrSubD = nullptr;
    // Card 39B2 (docs/commands/batch39_plan.md): mode none, or an empty list (faces=[] ...) with mode set, clears every
    // picked part (a polysurface's faces and edges, a mesh's faces, a SubD's faces, edges and vertices, control points),
    // so the gumball and the part dots leave the view. Before, an empty list was refused and nothing cleared SubD picks.
    if (cmd == u"parts" && !req.contains(QStringLiteral("where")) && !req.contains(QStringLiteral("group")) && !req.contains(QStringLiteral("mirror"))) {
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
        bool emptyList = false;
        for (const char* k : {"faces", "edges", "vertices"})
            if (req.value(QLatin1String(k)).isArray() && req.value(QLatin1String(k)).toArray().isEmpty()) emptyList = true;
        if (mode == u"none" || (mode == u"set" && emptyList)) {
            clearPickedParts();
            say(QStringLiteral("[AI] select_parts none (picked parts cleared)"));  // i18n: as is (the channel's own lines are English)
            return {{"ok", true}, {"faces", QJsonArray{}}, {"note", QStringLiteral("Every picked part cleared (faces, edges, vertices of any object).")}};
        }
    }
    // Card 34C (docs/commands/ai_freeform.md): parts by a condition (where=, group=) and their mirror partners (mirror=),
    // made into indices first (MainWindowMcpSubD.cpp).
    if (cmd == u"parts" && (req.contains(QStringLiteral("where")) || req.contains(QStringLiteral("group")) || req.contains(QStringLiteral("mirror")))) {
        // Card 35L-B: a polysurface's faces and edges by where= too (core/BrepWhere.h); group= and mirror= stay a mesh's or SubD's.
        std::unique_ptr<ON_Brep> holder;
        const dn::Object* any = m_doc.find(id);
        const bool brepWhere = any && dn::polysurfaceOf(*any, holder) && !req.contains(QStringLiteral("group")) && !req.contains(QStringLiteral("mirror"));
        if (!meshOrSubD && !brepWhere)
            return partsFail(m_doc.find(id) ? QStringLiteral("where=, group= and mirror= pick a mesh's or SubD's parts (object %1 is not one).").arg(qint64(id))
                                            : QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));
        QString why, said;
        const auto given = mcpPartsWhere(req, why, said);
        if (!given) return partsFail(why);
        QJsonObject r = mcpPartsRequest(*given, cmd);
        if (r.value(QStringLiteral("ok")).toBool()) r["note"] = said + QLatin1Char(' ') + r.value(QStringLiteral("note")).toString();
        return r;
    }
    if (cmd == u"parts" && (meshOrSubD || req.contains(QStringLiteral("vertices")))) {
        int given = 0;
        dn::PartKind k = dn::PartKind::Face;
        for (const auto& [key, kind] : {std::pair{"faces", dn::PartKind::Face}, std::pair{"edges", dn::PartKind::Edge},
                                        std::pair{"vertices", dn::PartKind::Vertex}})
            if (req.contains(QLatin1String(key))) ++given, k = kind;
        if (given != 1)
            return partsFail(QStringLiteral("Give one of faces, edges or vertices (a list of indices from list_faces / list_edges / list_vertices)."));
        if (!meshOrSubD)
            return partsFail(m_doc.find(id) ? QStringLiteral("vertices by index are for meshes and SubD (object %1 is not one).").arg(qint64(id))
                                            : QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));
        const QString key = QString::fromLatin1(dn::partsWord(k));
        const std::vector<int> idx = indicesOf(req.value(key));
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
        const bool subd = ON_SubD::Cast(meshOrSubD->geometry.get());
        const dn::PartsPicked picked =
            dn::selectMeshSubDParts(m_doc, m_runner.active() ? &m_runner.prompt() : nullptr, id, idx, k, mode.toStdString());
        if (!picked.why.empty()) return partsFail(QString::fromStdString(picked.why));
        QJsonObject o{{"ok", true}, {"kind", subd ? QStringLiteral("SubD") : QStringLiteral("Mesh")}};
        if (picked.input) {  // a mesh's parts, given to the waiting command as a box over them would
            say(QStringLiteral("[AI] select_parts %1 %2 of mesh %3 given to %4")  // i18n: as is (the channel's own lines are English)
                    .arg(int(idx.size()))
                    .arg(key)
                    .arg(qint64(id))
                    .arg(QString::fromStdString(m_runner.runningName())));
            if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
            m_runner.input(*picked.input);
            QApplication::processEvents();
            m_aiOwns = m_runner.active();
            QJsonArray list;
            for (const auto& [oid, i] : picked.input->parts) list.append(QJsonObject{{"id", qint64(oid)}, {"index", i}});
            o[key] = list;
            o["given"] = true;
            o["running"] = m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString();
            o["prompt"] = QString::fromStdString(m_runner.promptLine());
            o["note"] = QStringLiteral("Given to the command as a box over them would be (send_input key=Enter when it waits for "
                                       "more). Indices may change after an edit: list again.");
            return o;
        }
        if (!subd) {
            // Batch 30C (docs/commands/ai_native_schema.md): a mesh's faces picked on their own.
            QJsonArray faces;
            for (int i : dn::pickedMeshFaceIndices(m_doc, id)) faces.append(QJsonObject{{"id", qint64(id)}, {"index", i}});
            say(QStringLiteral("[AI] select_parts %1 faces of mesh %2 (%3 picked)")  // i18n: as is (the channel's own lines are English)
                    .arg(mode)
                    .arg(qint64(id))
                    .arg(faces.size()));
            o[key] = faces;
            o["note"] = QStringLiteral("Picked as Ctrl+Shift clicks pick a mesh's faces: Delete (or DeleteMeshFaces) deletes only "
                                       "these faces, ExtractMeshFaces makes them a mesh of their own. Indices may change after an "
                                       "edit: list again.");
            return o;
        }
        QJsonArray list;
        for (int i : dn::pickedSubDIndices(m_doc, id, k)) list.append(QJsonObject{{"id", qint64(id)}, {"index", i}});
        say(QStringLiteral("[AI] select_parts %1 %2 of SubD %3 (%4 picked)")  // i18n: as is (the channel's own lines are English)
                .arg(mode, key)
                .arg(qint64(id))
                .arg(list.size()));
        updateGumball();
        o[key] = list;
        o["note"] = QStringLiteral("Picked as Ctrl+Shift clicks pick SubD parts: a command on SubD parts (Crease, Bevel, "
                                   "ExtrudeSubD, MergeFaces ...) starts with them, and Move, Rotate, Scale and the gumball move "
                                   "them. Indices may change after an edit: list again.");
        return o;
    }
    // Batch 32B (docs/commands/ai_native_features.md): a feature by its list_features number, its faces or edges given
    // as clicks (one) or a box (several) would give them.
    if (cmd == u"part" && req.contains(QStringLiteral("feature"))) {
        if (!m_runner.active())
            return partsFail(QStringLiteral("No command is waiting for faces or edges: start one first (run_command MoveHole, RemoveFeature, "
                                            "FilletEdge ...), or pick the feature's faces with select_parts (list_features lists them)."));
        if (!req.value(QStringLiteral("feature")).isDouble() || !req.value(QStringLiteral("id")).isDouble())
            return partsFail(QStringLiteral("feature needs the object's id and the feature's number: {\"id\": 3, \"feature\": 2} (list_features)."));
        const dn::FeatureGiven g = dn::featureInput(m_doc, m_runner.prompt(), id, req.value(QStringLiteral("feature")).toInt(-1));
        if (!g.why.empty()) return partsFail(QString::fromStdString(g.why));
        say(QStringLiteral("[AI] feature %1 of %2").arg(req.value(QStringLiteral("feature")).toInt()).arg(qint64(id)));  // i18n: as is
        if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
        m_runner.input(*g.input);
        QApplication::processEvents();
        m_aiOwns = m_runner.active();
        return {{"ok", true},
                {"given", QString::fromStdString(g.what)},
                {"running", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                {"prompt", QString::fromStdString(m_runner.promptLine())}};
    }
    if (cmd == u"part" && (meshOrSubD || req.contains(QStringLiteral("vertex")))) {
        if (!m_runner.active())
            return partsFail(QStringLiteral("No command is waiting for a part: start one first (run_command InsertEdge, ExtractMeshFaces ...), "
                                            "or pick SubD parts with select_parts before a command that works on them."));
        int given = 0, index = -1;
        dn::PartKind k = dn::PartKind::Face;
        for (const auto& [key, kind] : {std::pair{"face", dn::PartKind::Face}, std::pair{"edge", dn::PartKind::Edge},
                                        std::pair{"vertex", dn::PartKind::Vertex}})
            if (req.contains(QLatin1String(key))) ++given, k = kind, index = req.value(QLatin1String(key)).toInt(-1);
        if (given != 1) return partsFail(QStringLiteral("part needs the object's id and one of \"face\", \"edge\" or \"vertex\" (an index from list_faces / list_edges / list_vertices)."));
        if (!meshOrSubD)
            return partsFail(m_doc.find(id) ? QStringLiteral("A vertex by index is for meshes and SubD (object %1 is not one).").arg(qint64(id))
                                            : QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));
        const dn::PartGiven g = dn::meshSubDPartInput(m_doc, m_runner.prompt(), id, k, index);
        if (!g.why.empty()) return partsFail(QString::fromStdString(g.why));
        say(QStringLiteral("[AI] part %1 %2 of %3").arg(QString::fromLatin1(dn::partWord(k))).arg(index).arg(qint64(id)));  // i18n: as is
        QJsonObject o{{"ok", true}};
        if (g.pick) {
            m_doc.clearSelection();  // as a Ctrl+Shift click while the command collects parts
            m_doc.selectSubDPart(*g.pick, true);
            o["picked"] = QStringLiteral("SubD %1 %2 added to the parts the command collects (send_input key=Enter when all are given).")
                              .arg(QString::fromLatin1(dn::partWord(k)))
                              .arg(index);
        } else {
            if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
            m_runner.input(*g.input);
            o["at"] = pointJson(g.input->point);
        }
        QApplication::processEvents();
        m_aiOwns = m_runner.active();
        o["running"] = m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString();
        o["prompt"] = QString::fromStdString(m_runner.promptLine());
        return o;
    }
    if (cmd == u"parts") {
        const bool faces = req.contains(QStringLiteral("faces"));
        if (faces == req.contains(QStringLiteral("edges")))
            return partsFail(QStringLiteral("Give faces or edges (a list of indices from list_faces / list_edges), not both."));
        const std::vector<int> idx = indicesOf(req.value(faces ? QStringLiteral("faces") : QStringLiteral("edges")));
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
        const std::string why = dn::selectParts(m_doc, id, idx, faces, mode.toStdString());
        if (!why.empty()) return partsFail(QString::fromStdString(why));
        const auto picked = faces ? m_doc.faceParts() : m_doc.edgeParts();
        say(QStringLiteral("[AI] select_parts %1 %2 of %3 (%4 picked)")  // i18n: as is (the channel's own lines are English)
                .arg(mode, faces ? QStringLiteral("faces") : QStringLiteral("edges"))
                .arg(qint64(id))
                .arg(picked.size()));
        updateGumball();
        return {{"ok", true}, {faces ? "faces" : "edges", partsJson(m_doc, picked, faces)}, {"note", note}};
    }
    if (cmd == u"part" && !req.contains(QStringLiteral("face")) && !req.contains(QStringLiteral("edge")) &&
        (req.contains(QStringLiteral("where")) || req.contains(QStringLiteral("plane")) || req.contains(QStringLiteral("loop")))) {
        // Card 39J3: a polysurface's edges (or faces) by where they are, given to the waiting command one by one as
        // clicks on them would be (FilletEdge, ChamferEdge ... collect them; Enter, or the size, finishes).
        if (!m_runner.active())
            return partsFail(QStringLiteral("No command is waiting for edges: start one first (run_command FilletEdge Radius=2), or pick "
                                            "them with select_parts where= before it."));
        QString why, loopSaid;
        const auto merged = mcpPlaneLoop(m_doc, req, why, loopSaid);
        if (!merged) return partsFail(why);
        const dn::Object* o = m_doc.find(id);
        const bool faces = m_runner.prompt().pickFaces && !m_runner.prompt().pickEdges;
        const auto idx = o ? mcpWhereIndices(*o, int(faces ? dn::PartKind::Face : dn::PartKind::Edge), merged->value(QStringLiteral("where")), why) : std::nullopt;
        if (!idx) return partsFail(why.isEmpty() ? QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)) : why);
        if (idx->empty())
            return partsFail(QStringLiteral("No %1 of object %2 meets where=%3 (list_%1 with the same where= shows what each is). Nothing was given.")
                                 .arg(faces ? QStringLiteral("face") : QStringLiteral("edge"))
                                 .arg(qint64(id))
                                 .arg(QString::fromUtf8(QJsonDocument(merged->value(QStringLiteral("where")).toObject()).toJson(QJsonDocument::Compact))));
        const std::string running = m_runner.runningName();
        QStringList given;
        for (int i : *idx) {
            std::string w;
            auto in = dn::partInput(m_doc, m_runner.prompt(), id, faces ? i : -1, faces ? -1 : i, w);
            if (!in) {
                if (given.isEmpty()) return partsFail(QString::fromStdString(w));
                break;
            }
            if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
            m_runner.input(*in);
            QApplication::processEvents();
            given << QString::number(i);
            if (!m_runner.active() || m_runner.runningName() != running) break;
        }
        m_aiOwns = m_runner.active();
        say(QStringLiteral("[AI] part %1 %2 of %3 by where=").arg(faces ? QStringLiteral("faces") : QStringLiteral("edges"), given.join(u','), QString::number(qint64(id))));  // i18n: as is
        QString picked = QStringLiteral("%1 %2 of object %3 given to %4 (found by where=%5)")
                             .arg(faces ? QStringLiteral("Faces") : QStringLiteral("Edges"), given.join(QStringLiteral(", ")))
                             .arg(qint64(id))
                             .arg(QString::fromStdString(running))
                             .arg(QString::fromUtf8(QJsonDocument(merged->value(QStringLiteral("where")).toObject()).toJson(QJsonDocument::Compact)));
        if (!loopSaid.isEmpty()) picked += QStringLiteral("; loop: %1").arg(loopSaid);
        picked += m_runner.active() ? QStringLiteral(". send_input key=Enter (or the size) when all are given.") : QStringLiteral(".");
        return {{"ok", true},
                {"picked", picked},
                {"running", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                {"prompt", QString::fromStdString(m_runner.promptLine())}};
    }
    if (cmd == u"part") {
        if (!m_runner.active())
            return partsFail(QStringLiteral("No command is waiting for a face or an edge: start one first (run_command FilletEdge, MoveFace ...)."));
        const int face = req.contains(QStringLiteral("face")) ? req.value(QStringLiteral("face")).toInt(-1) : -1;
        const int edge = req.contains(QStringLiteral("edge")) ? req.value(QStringLiteral("edge")).toInt(-1) : -1;
        // A negative index given is still a wrong index (not "none given").
        if ((req.contains(QStringLiteral("face")) && face < 0) || (req.contains(QStringLiteral("edge")) && edge < 0))
            return partsFail(QString::fromStdString(dn::checkParts(m_doc, id, {-1}, req.contains(QStringLiteral("face")))));
        std::string why;
        auto in = dn::partInput(m_doc, m_runner.prompt(), id, face, edge, why);
        if (!in) return partsFail(QString::fromStdString(why));
        // Batch 33A (docs/commands/ai_native_intents.md): at=[x, y, z], the point on the face the click is at.
        if (req.contains(QStringLiteral("at"))) {
            const QJsonArray at = req.value(QStringLiteral("at")).toArray();
            const dn::Object* o = m_doc.find(id);
            const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (face < 0 || !b || at.size() != 3 || !at.at(0).isDouble() || !at.at(1).isDouble() || !at.at(2).isDouble())
                return partsFail(QStringLiteral("at goes with a polysurface's face: part={\"id\": 3, \"face\": 5, \"at\": [x, y, z]}."));
            const ON_3dPoint p(at.at(0).toDouble(), at.at(1).toDouble(), at.at(2).toDouble());
            const ON_3dPoint on = dn::pointOnFace(*b, face, p);
            const double off = on.DistanceTo(p);
            if (!on.IsValid() || off > std::max(1e3 * m_doc.absoluteTolerance(), 1e-3 * b->BoundingBox().Diagonal().Length()))
                return partsFail(QStringLiteral("at is %1 off face %2 of object %3: give a point on the face (list_faces gives each face's point).")
                                     .arg(dn::sig6(off))
                                     .arg(face)
                                     .arg(qint64(id)));
            in->point = on;
        }
        say(QStringLiteral("[AI] part %1 %2 of %3")  // i18n: as is (the channel's own lines are English)
                .arg(face >= 0 ? QStringLiteral("face") : QStringLiteral("edge"))
                .arg(face >= 0 ? face : edge)
                .arg(qint64(id)));
        if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
        m_runner.input(*in);
        QApplication::processEvents();
        m_aiOwns = m_runner.active();
        QJsonObject given{{"ok", true},
                          {"at", pointJson(in->point)},
                          {"running", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                          {"prompt", QString::fromStdString(m_runner.promptLine())}};
        if (const dn::Object* o = m_doc.find(id))  // card 60A: which part, by index and name
            given["part"] = QString::fromStdString(dn::partWords(*o, face >= 0, face >= 0 ? face : edge, m_doc.absoluteTolerance()));
        return given;
    }
    // Batch 28A (docs/commands/mcp_ai_followups.md): an object by id for a command waiting for objects or a curve.
    if (cmd == u"give_object") {
        if (!m_runner.active())
            return partsFail(QStringLiteral("No command is waiting for an object: start one first (run_command Sweep1, ArrayCrv ...), "
                                            "or select objects with select before a command that works on the selection."));
        if (!req.value(QStringLiteral("id")).isDouble()) return partsFail(QStringLiteral("object needs the object's id: {\"id\": 3} (get_scene lists them)."));
        const QString end = req.value(QStringLiteral("end")).toString().trimmed().toLower();
        const dn::ObjectGiven given = dn::objectInput(m_doc, m_runner.prompt(), id, end.toStdString());
        if (!given.why.empty()) return partsFail(QString::fromStdString(given.why));
        say(QStringLiteral("[AI] object %1%2").arg(qint64(id)).arg(end.isEmpty() ? QString() : QLatin1Char(' ') + end));  // i18n: as is
        if (given.select) {
            m_doc.select(id, true);  // as a click adds it while the command selects
        } else {
            if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
            m_runner.input(*given.input);
        }
        QApplication::processEvents();
        m_aiOwns = m_runner.active();
        QJsonObject o{{"ok", true},
                      {"running", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                      {"prompt", QString::fromStdString(m_runner.promptLine())}};
        if (given.select) o["selected"] = qint64(id);
        else o["at"] = pointJson(given.input->point);
        if (!given.note.empty()) o["note"] = QString::fromStdString(given.note);
        return o;
    }
    if (cmd == u"push_face") {
        if (m_runner.active())
            return partsFail(QStringLiteral("%1 is running: finish it or cancel it (send_input key=Escape) before push_face.")
                                 .arg(QString::fromStdString(m_runner.runningName())));
        const QString b = req.value(QStringLiteral("boolean")).toString(QStringLiteral("auto")).toLower();
        if (b != u"auto" && b != u"none") return partsFail(QStringLiteral("boolean is auto or none."));
        if (!req.value(QStringLiteral("distance")).isDouble()) return partsFail(QStringLiteral("Give the distance (a number in the model's units; negative pushes in)."));
        const double distance = req.value(QStringLiteral("distance")).toDouble();
        std::vector<int> faces = indicesOf(req.value(QStringLiteral("faces")));
        if (faces.empty() && req.value(QStringLiteral("face")).isDouble()) faces = {req.value(QStringLiteral("face")).toInt()};
        const dn::FaceDragApplied a = dn::pushFaces(m_doc, id, faces, distance, b == u"none" ? dn::PushBoolean::None : dn::PushBoolean::Auto);
        if (!a.changed) {
            const QString why = QString::fromStdString(a.why);
            say(QStringLiteral("[AI] push_face refused: %1").arg(why));  // i18n: as is (the channel's own lines are English)
            return partsFail(why.contains(QStringLiteral("Nothing was changed")) ? why : why + QStringLiteral(" Nothing was changed."));
        }
        say(QStringLiteral("[AI] push_face %1 of %2 by %3").arg(int(faces.size())).arg(qint64(id)).arg(distance));  // i18n: as is
        QString line = qtr("Faces dragged (%1).", QString::fromStdString(a.how));
        if (a.joined) line += QLatin1Char(' ') + qtr("Joined with %1 solid(s) it was pushed into.", int(a.joined));
        if (a.carved) line += QLatin1Char(' ') + qtr("Carved %1 solid(s) it was pushed through.", int(a.carved));
        say(line);
        updateGumball();
        QJsonObject o{{"ok", true}, {"how", QString::fromStdString(a.how)}, {"joined", int(a.joined)}, {"carved", int(a.carved)},
                      {"faces", partsJson(m_doc, m_doc.faceParts(), true)}, {"note", note}};
        if (const dn::Object* obj = m_doc.find(id)) {
            const ON_BoundingBox box = dn::objectBox(m_doc, *obj);
            if (box.IsValid()) {
                o["min"] = pointJson(box.m_min);
                o["max"] = pointJson(box.m_max);
                o["size"] = pointJson(ON_3dPoint(box.m_max - box.m_min));
            }
        }
        return o;
    }
    return partsFail(QStringLiteral("Unknown cmd %1.").arg(cmd));
}

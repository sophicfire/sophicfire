// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34C (docs/commands/ai_freeform.md): organic modelling for MCP clients, the window's side.
//   select_parts / list_* where=   a SubD's (or mesh's) parts picked by a condition (core/SubDRegions.h): on a plane, the
//                                  boundary, an edge loop or ring from one edge, facing a way, in a box, a named face
//                                  group, creased, extraordinary; mirror= adds their partners across a plane.
//   subd {op, ...}                 the SubD intents (the bridge's src/McpIntentSubD.cpp wraps each in a plan: one undo
//                                  step, dry_run on a copy): thicken, smooth, crease, subd_from_blocks, grow, bridge.
// The answers are English, for the AI client (as the channel's other answers).
#include "MainWindow.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/BrepWhere.h"
#include "core/IntentChecks.h"
#include "core/MeshSubDParts.h"
#include "core/ModelCheck.h"
#include "core/Openings.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SubDSymmetry.h"

namespace {

dn::json::Value toCoreValue(const QJsonValue& v)
{
    QJsonArray wrap{v};
    auto parsed = dn::json::parse(QJsonDocument(wrap).toJson(QJsonDocument::Compact).toStdString());
    if (!parsed || !parsed->isArray() || parsed->items.empty()) return {};
    return parsed->items[0];
}

QJsonObject subdFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QString num(double v) { return QString::number(dn::sig6(v), 'g', 6); }
QString pt(const ON_3dPoint& p) { return QStringLiteral("%1,%2,%3").arg(num(p.x), num(p.y), num(p.z)); }

dn::PartKind kindOf(const QString& w, bool& ok)
{
    ok = true;
    if (w.startsWith(u"face")) return dn::PartKind::Face;
    if (w.startsWith(u"edge")) return dn::PartKind::Edge;
    if (w.startsWith(u"vert")) return dn::PartKind::Vertex;
    ok = false;
    return dn::PartKind::Face;
}

QString boxText(const ON_BoundingBox& b)
{
    if (!b.IsValid()) return QStringLiteral("(no box)");
    const ON_3dVector d = b.Diagonal();
    return QStringLiteral("%1 x %2 x %3 (from %4 to %5)").arg(num(d.x), num(d.y), num(d.z), pt(b.m_min), pt(b.m_max));
}

}  // namespace

std::optional<std::vector<int>> MainWindow::mcpWhereIndices(const dn::Object& o, int kind, const QJsonValue& where, QString& why)
{
    const auto t = dn::partTopo(o);
    std::unique_ptr<ON_Brep> holder;
    if (const ON_Brep* b = t ? nullptr : dn::polysurfaceOf(o, holder); b && dn::PartKind(kind) != dn::PartKind::Vertex) {
        // Card 35L-B (docs/commands/ai_modeling_logic.md): a polysurface's faces and edges by what they are (core/BrepWhere.h).
        std::string w;
        const auto out = dn::brepPartsWhere(*b, dn::PartKind(kind) == dn::PartKind::Face, toCoreValue(where), m_doc.absoluteTolerance(), &w);
        if (!out) why = QString::fromStdString(w);
        return out;
    }
    if (!t) {
        why = QStringLiteral("where= picks a mesh's or SubD's parts, or a polysurface's faces and edges (object %1 is none of them).").arg(qint64(o.id));
        return std::nullopt;
    }
    std::string w;
    const auto out = dn::partsWhere(*t, dn::PartKind(kind), toCoreValue(where), &w);
    if (!out) why = QString::fromStdString(w);
    return out;
}

std::optional<QJsonObject> MainWindow::mcpPartsWhere(const QJsonObject& req, QString& why, QString& said)
{
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    const dn::Object* o = m_doc.find(id);
    if (!o) {
        why = QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id));
        return std::nullopt;
    }
    // Which kind: the list given, kind=, or faces (a group names faces).
    QString key;
    for (const char* k : {"faces", "edges", "vertices"})
        if (req.contains(QLatin1String(k))) key = QLatin1String(k);
    if (key.isEmpty()) key = req.value(QStringLiteral("kind")).toString(QStringLiteral("faces")).toLower();
    bool ok = false;
    const dn::PartKind k = kindOf(key, ok);
    if (!ok) {
        why = QStringLiteral("kind is faces, edges or vertices (not '%1').").arg(key);
        return std::nullopt;
    }
    key = QString::fromLatin1(dn::partsWord(k));
    QJsonObject where = req.value(QStringLiteral("where")).toObject();
    if (req.contains(QStringLiteral("where")) && !req.value(QStringLiteral("where")).isObject()) {
        why = QStringLiteral("where is an object of conditions, e.g. {\"z\": 0, \"boundary\": true} (describe_tool select_parts lists them).");
        return std::nullopt;
    }
    if (req.contains(QStringLiteral("group"))) where[QStringLiteral("group")] = req.value(QStringLiteral("group"));
    std::vector<int> picked;
    bool any = false;
    if (req.value(key).isArray()) {
        for (const auto& v : req.value(key).toArray()) picked.push_back(v.toInt(-1));
        any = true;
    }
    QStringList how;
    if (!where.isEmpty()) {
        const auto found = mcpWhereIndices(*o, int(k), where, why);
        if (!found) return std::nullopt;
        if (any) {
            std::vector<int> both;
            for (int i : picked)
                if (std::find(found->begin(), found->end(), i) != found->end()) both.push_back(i);
            picked = both;
        } else {
            picked = *found;
        }
        how << QStringLiteral("%1 %2 met the condition %3").arg(picked.size()).arg(key, QString::fromUtf8(QJsonDocument(where).toJson(QJsonDocument::Compact)));
        // Card 39K-bug: the tolerance a place was matched within (in scale with the object unless tol= gave it).
        if (const auto t = dn::partTopo(*o))
            for (const char* place : {"x", "y", "z", "plane", "centre", "center"})
                if (where.contains(QLatin1String(place))) {
                    how.last() += QStringLiteral(" (within %1 of it%2)")
                                      .arg(dn::partsWhereTolerance(*t, toCoreValue(where)), 0, 'g', 4)
                                      .arg(where.contains(QStringLiteral("tol")) ? QStringLiteral(": tol= given") : QStringLiteral(": in scale with the object; tol= sets it"));
                    break;
                }
        any = true;
    }
    if (!any) {
        why = QStringLiteral("Give the %1 (indices), where= (a condition) or group= (a face group's name).").arg(key);
        return std::nullopt;
    }
    if (req.contains(QStringLiteral("mirror"))) {
        // Batch 35: "x" mirrors about the object's own middle (its Symmetry plane, else its box centre), and says so.
        const auto t = dn::partTopo(*o);
        const auto* sd = ON_SubD::Cast(o->geometry.get());
        std::string planeSaid;
        const auto plane = dn::objectMirrorPlane(toCoreValue(req.value(QStringLiteral("mirror"))), t ? t->pts : std::vector<ON_3dPoint>{},
                                                 sd ? dn::subdSymmetry(*sd) : ON_Symmetry::Unset, &planeSaid);
        if (!plane || !t) {
            why = QStringLiteral("mirror is \"x\", \"y\", \"z\" (the plane square to that axis through the object's middle: its Symmetry plane, else its box centre) or {\"origin\": [x, y, z], \"normal\": [x, y, z]}.");
            return std::nullopt;
        }
        const auto partners = dn::mirrorPartners(*t, k, picked, *plane, 1e-4 * t->size);
        int missing = 0, added = 0;
        for (size_t i = 0; i < partners.size(); ++i) {
            if (partners[i] < 0) {
                ++missing;
                continue;
            }
            if (std::find(picked.begin(), picked.end(), partners[i]) == picked.end()) picked.push_back(partners[i]), ++added;
        }
        how << QStringLiteral("%1 mirror partners added across %2").arg(added).arg(QString::fromStdString(planeSaid)) +
                   (missing ? QStringLiteral(" (%1 had none: the net is not symmetric there)").arg(missing) : QString());
    }
    if (picked.empty()) {
        why = QStringLiteral("Nothing was picked: no %1 met the condition%2. Nothing was changed.")
                  .arg(key, where.isEmpty() ? QString() : QStringLiteral(" ") + QString::fromUtf8(QJsonDocument(where).toJson(QJsonDocument::Compact)));
        // Card 39G3: where the nearest parts are (a SubD's side faces round z=300 are not "on" the plane z=300).
        if (const auto t = dn::partTopo(*o); t && !where.isEmpty())
            if (const std::string near = dn::partsWhereNearest(*t, k, toCoreValue(where)); !near.empty())
                why += QStringLiteral(" ") + QString::fromStdString(near);
        return std::nullopt;
    }
    std::sort(picked.begin(), picked.end());
    QJsonObject given{{"cmd", "parts"}, {"id", req.value(QStringLiteral("id"))}, {"mode", req.value(QStringLiteral("mode")).toString(QStringLiteral("set"))}};
    QJsonArray list;
    for (int i : picked) list.append(i);
    given[key] = list;
    said = how.join(QStringLiteral("; ")) + QStringLiteral(".");
    return given;
}

namespace {

// The faces an op works on: faces= (indices), group= (a face group's name) or where= (a condition); all of the SubD
// when none is given and `allIfNone`.
using WhereFn = std::function<std::optional<std::vector<int>>(const dn::Object&, const QJsonValue&, QString&)>;
std::optional<std::vector<int>> facesFor(const WhereFn& where, const dn::Object& o, const QJsonObject& req, const QString& prefix, QString& why,
                                         QString& said)
{
    const QString fk = prefix.isEmpty() ? QStringLiteral("faces") : prefix;
    const QJsonValue v = req.value(fk);
    std::vector<int> out;
    // from / to (bridge): a group's name, a list of faces or a condition.
    if (!prefix.isEmpty()) {
        if (v.isString()) {
            out = dn::groupFaces(o, v.toString().toStdString());
            if (out.empty()) why = QStringLiteral("%1: no faces are named '%2' (name_object faces=[...] name=\"%2\" names a group).").arg(fk, v.toString());
            said = QStringLiteral("group %1 (%2 faces)").arg(v.toString()).arg(out.size());
            return why.isEmpty() ? std::optional(out) : std::nullopt;
        }
        if (v.isArray()) {
            for (const auto& x : v.toArray()) out.push_back(x.toInt(-1));
            said = QStringLiteral("%1 faces").arg(out.size());
            return out;
        }
        if (v.isObject()) {
            const auto f = where(o, v, why);
            if (f) said = QStringLiteral("%1 faces by condition").arg(f->size());
            return f;
        }
        why = QStringLiteral("%1 is a face group's name, a list of face indices or a condition (where).").arg(fk);
        return std::nullopt;
    }
    if (v.isArray()) {
        for (const auto& x : v.toArray()) out.push_back(x.toInt(-1));
        said = QStringLiteral("%1 faces").arg(out.size());
    }
    if (req.contains(QStringLiteral("group"))) {
        const QString g = req.value(QStringLiteral("group")).toString();
        const auto in = dn::groupFaces(o, g.toStdString());
        if (in.empty()) {
            why = QStringLiteral("no faces are named '%1' (name_object faces=[...] name=\"%1\" names a group).").arg(g);
            return std::nullopt;
        }
        out.insert(out.end(), in.begin(), in.end());
        said = QStringLiteral("group %1 (%2 faces)").arg(g).arg(in.size());
    }
    if (req.contains(QStringLiteral("where"))) {
        const auto f = where(o, req.value(QStringLiteral("where")), why);
        if (!f) return std::nullopt;
        out.insert(out.end(), f->begin(), f->end());
        said = QStringLiteral("%1 faces by condition").arg(f->size());
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) return std::nullopt;
    return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}

}  // namespace

QJsonObject MainWindow::mcpSubDRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    QStringList lines;  // the result, for the client
    const WhereFn whereFaces = [this](const dn::Object& o, const QJsonValue& v, QString& why) {
        return mcpWhereIndices(o, int(dn::PartKind::Face), v, why);
    };
    // ---- subd_from_blocks: a new SubD.
    if (op == u"subd_from_blocks") {
        std::vector<dn::Block> blocks;
        const QJsonArray list = req.value(QStringLiteral("blocks")).toArray();
        if (list.isEmpty()) return subdFail(QStringLiteral("blocks is a list: [{\"min\": [x, y, z], \"max\": [x, y, z]} for a box, {\"cylinder\": {\"start\": [x, y, z], \"end\": [x, y, z], \"radius\": r}} ...]."));
        for (int i = 0; i < list.size(); ++i) {
            const QJsonObject b = list[i].toObject();
            dn::Block k;
            if (b.contains(QStringLiteral("cylinder"))) {
                const QJsonObject c = b.value(QStringLiteral("cylinder")).toObject();
                const auto s = pointOf(c.value(QStringLiteral("start"))), e = pointOf(c.value(QStringLiteral("end")));
                const double r = c.value(QStringLiteral("radius")).toDouble();
                if (!s || !e || r <= 0) return subdFail(QStringLiteral("block %1: a cylinder is {\"start\": [x, y, z], \"end\": [x, y, z], \"radius\": r}.").arg(i));
                const ON_3dVector d = *e - *s;
                int axis = -1;
                for (int a = 0; a < 3; ++a)
                    if (std::fabs(d[a]) > 0 && std::fabs(d[(a + 1) % 3]) < 1e-9 * d.Length() && std::fabs(d[(a + 2) % 3]) < 1e-9 * d.Length()) axis = a;
                if (axis < 0) return subdFail(QStringLiteral("block %1: a cylinder's axis runs along x, y or z (start and end differ in one coordinate).").arg(i));
                k.cylinder = true;
                k.axis = axis;
                k.radius = r;
                k.centre = *s;
                ON_3dPoint lo = *s, hi = *e;
                for (int a = 0; a < 3; ++a)
                    if (a != axis) lo[a] -= r, hi[a] += r;
                k.box.Set(lo, false);
                k.box.Set(hi, true);
            } else {
                const QJsonObject bx = b.contains(QStringLiteral("box")) ? b.value(QStringLiteral("box")).toObject() : b;
                const auto mn = pointOf(bx.value(QStringLiteral("min"))), mx = pointOf(bx.value(QStringLiteral("max")));
                if (!mn || !mx) return subdFail(QStringLiteral("block %1: a box is {\"min\": [x, y, z], \"max\": [x, y, z]}.").arg(i));
                k.box.Set(*mn, false);
                k.box.Set(*mx, true);
            }
            blocks.push_back(k);
        }
        const int segments = req.value(QStringLiteral("segments")).toInt(2);
        std::string why;
        dn::SubDNet net = dn::blocksNet(blocks, segments, &why);
        if (net.faces.empty()) return subdFail(QString::fromStdString(why));
        // Card 37E: kept inside the blocks (a concave corner bulged past them), and with fill=true stretched to span them.
        // Card 59E-1 (a_org_12: one block came out at 84 %, scaled up by 1.19 by hand): fill is the default.
        const bool fill = req.value(QStringLiteral("fill")).toBool(true);
        const dn::BlocksFit fit = dn::fitNetToBlocks(net, blocks, fill, &why);
        auto s = dn::subdOfNet(net, nullptr, &why);
        if (!s) return subdFail(QString::fromStdString(why));
        m_doc.beginUndo("[AI] subd_from_blocks");
        const dn::ObjectId id = m_doc.add(*s, m_doc.currentLayer());
        if (req.contains(QStringLiteral("name"))) m_doc.setObjectName(id, req.value(QStringLiteral("name")).toString().toStdString());
        m_doc.endUndo();
        const dn::Object* o = m_doc.find(id);
        const dn::SubDQuality q = dn::subdQuality(dn::subdTopo(*s));
        lines << QStringLiteral("SubD %1 made from %2 blocks: a cage of %3 faces (%4 points, %5 extraordinary), closed: %6.")
                     .arg(qint64(id)).arg(blocks.size()).arg(net.faces.size()).arg(net.pts.size()).arg(q.extraordinary.size())
                     .arg(s->IsSolid() ? QStringLiteral("yes") : QStringLiteral("no"));
        lines << QStringLiteral("smooth surface: %1; its cage (control points): %2.").arg(boxText(dn::objectBox(m_doc, *o)), boxText(s->BoundingBox()));
        lines << QStringLiteral("check continuity (its NURBS form, ToNURBS): %1.")
                     .arg(QString::fromStdString(dn::subdNurbsContinuity(o->geometry, m_doc.absoluteTolerance()).text()));
        if (fill)
            lines << QStringLiteral("fill: the smooth surface stretched %1 x %2 x %3 to span the blocks' box (it rounds their edges and corners inside it).")
                         .arg(num(fit.scale.x), num(fit.scale.y), num(fit.scale.z));
        if (fit.outsideBefore > 1e-6 * dn::objectBox(m_doc, *o).Diagonal().Length())
            lines << QStringLiteral("kept inside the blocks: the smooth surface lay up to %1 past them (a concave corner); fitted it lies %2 past them at most.")
                         .arg(num(fit.outsideBefore), num(fit.outsideAfter));
        lines << QStringLiteral("%1; segments=%2 (more hugs the blocks closer)%3. "
                                "Name parts of it with name_object faces=[...] (list_faces where={\"box\": ...} finds them).")
                     .arg(fill ? QStringLiteral("The rule: the smooth surface spans the blocks' overall box (their outermost face each way) and never lies "
                                                "past the blocks; it rounds their edges and corners inside them")
                               : QStringLiteral("The smooth surface lies inside the blocks and rounds their edges"))
                     .arg(std::clamp(segments, 1, 16))
                     .arg(fill ? QStringLiteral("; fill=false leaves it unstretched, rounder and smaller") : QStringLiteral("; fill=true (the default) stretches it to span the blocks' size"));
        return {{"ok", true}, {"id", qint64(id)}, {"result", QJsonArray::fromStringList(lines)}};
    }
    // ---- the ops on one SubD.
    const QJsonValue idv = req.value(QStringLiteral("id"));
    dn::ObjectId id = 0;
    if (idv.isString()) {
        for (const dn::Object& x : m_doc.objects())
            if (QString::fromStdString(x.name).compare(idv.toString(), Qt::CaseInsensitive) == 0) id = x.id;
        if (!id) return subdFail(QStringLiteral("No object is named '%1' (get_scene lists names).").arg(idv.toString()));
    } else {
        id = dn::ObjectId(idv.toDouble());
    }
    const dn::Object* o = m_doc.find(id);
    if (!o) return subdFail(QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));
    const auto* s = ON_SubD::Cast(o->geometry.get());
    if (!s) return subdFail(QStringLiteral("Object %1 is not a SubD (ToSubD makes one from a mesh or polysurface).").arg(qint64(id)));
    const std::shared_ptr<const ON_Geometry> keepAlive = o->geometry;  // the old SubD while the new one is made
    dn::SubDNet net = dn::subdNet(*s);
    std::string why;
    QString said;
    QString whyQ;
    auto put = [&](const char* undo) -> bool {
        m_doc.beginUndo(undo);
        const ON_SubD* made = nullptr;
        const bool ok = dn::replaceWithNet(m_doc, id, net, why, &made);
        m_doc.endUndo();
        return ok;
    };
    const ON_BoundingBox before = dn::objectBox(m_doc, *o);
    const std::vector<ON_3dPoint> pointsBefore = dn::subdControlPoints(*s);  // symmetry=: the plane through the middle before the edit
    if (op == u"thicken") {
        const double t = req.value(QStringLiteral("thickness")).toDouble();
        if (!(t > 0)) return subdFail(QStringLiteral("thickness is a length more than 0."));
        const bool region = req.contains(QStringLiteral("group")) || req.contains(QStringLiteral("faces")) || req.contains(QStringLiteral("where"));
        // Batch 35 (34F issue 4): a region grows outward unless told (a layer on top of it, as the card says); the
        // whole SubD inward (the outside stays).
        const QString side = req.value(QStringLiteral("side")).toString(region ? QStringLiteral("out") : QStringLiteral("in")).toLower();
        if (side != u"in" && side != u"out") return subdFail(QStringLiteral("side is in (the wall grows inward, the outside stays) or out."));
        dn::OffsetMeasure m;
        if (!region) {
            // The whole SubD a shell: the smooth surface offset by the thickness and joined (a closed SubD: hollow).
            if (side == u"in" && s->IsSolid()) {  // card 35L-B: a wall thicker than half the thinnest part is refused first
                const dn::WallResult before = dn::thinnestWall(o->geometry, 0);
                if (const std::string no = before.measured ? dn::checkShell(t, before.thinnest, before.at, false) : std::string(); !no.empty())
                    return subdFail(QString::fromStdString(no));
            }
            auto made = dn::subdOffsetTrue(*s, side == u"in" ? -t : t, true, &m, &why, true);
            if (!made) return subdFail(QString::fromStdString(why));
            m_doc.beginUndo("[AI] intent thicken");
            m_doc.replace(id, *made);
            m_doc.endUndo();
            lines << QStringLiteral("SubD %1 made a shell %2 thick (the wall grown %3).").arg(qint64(id)).arg(num(t), side == u"in" ? QStringLiteral("inward") : QStringLiteral("outward"));
            lines << QStringLiteral("wall measured on the smooth surfaces: %1; fitted within %2.").arg(QString::fromStdString(m.text()), num(m.fitMiss));
            const dn::WallResult w = dn::thinnestWall(m_doc.find(id)->geometry, 0);
            if (w.measured)
                lines << QStringLiteral("check wall: thinnest %1, thickest %2, mean %3 (rays along the normals; at the rims and corners the rays run slanted).")
                             .arg(num(w.thinnest), num(w.thickest), num(w.mean));
        } else {
            const auto faces = facesFor(whereFaces, *o, req, QString(), whyQ, said);
            if (!faces) return subdFail(whyQ);
            if (faces->empty()) return subdFail(QStringLiteral("No faces to thicken."));
            const double signedT = side == u"in" ? -t : t;
            // Card 39J2: pressed in (side=in), the rim is inset first as ExtrudeSubD does (inset=, Auto: a fifth of the
            // faces' side), so the pressed region has a wall round it; inset=0 warns of zero thickness.
            QStringList thickenWarnings;
            std::unique_ptr<ON_SubD> insetHolder;
            const ON_SubD* base = s;
            {
                const double inset = req.contains(QStringLiteral("inset")) ? std::max(0.0, req.value(QStringLiteral("inset")).toDouble())
                                                                           : (side == u"in" ? 0.2 * dn::meanEdgeLength(net, *faces) : 0);
                if (side == u"in" && !(inset > 0))
                    thickenWarnings << QStringLiteral("pressed in with no inset: the region's rim has no wall (zero thickness; the smooth surface folds there); give inset=W");
                if (inset > 0) {
                    std::string note;
                    for (const auto& g : dn::faceRegions(net, *faces)) dn::insetRegion(net, g, inset, &note);
                    if (!note.empty()) thickenWarnings << QString::fromStdString(note);
                    insetHolder = dn::subdOfNet(net, s, &why);
                    if (!insetHolder) return subdFail(QString::fromStdString(why));
                    base = insetHolder.get();
                    lines << QStringLiteral("rim inset %1 first (a ring of faces round the region).").arg(num(inset));
                }
            }
            // Card 36B: on a coarse cage the SubD is subdivided first (the same shape) when that makes the layer even.
            const dn::EvenThicken even = dn::thickenFacesEven(net, *base, *faces, signedT, &m, &why, 0.1);
            const auto& sides = even.sides;
            if (sides.empty()) return subdFail(QString::fromStdString(why));
            const std::map<int, dn::FaceLabel> labelsBefore = o->faceLabels;
            m_doc.beginUndo("[AI] intent thicken");
            const bool ok = dn::replaceWithNet(m_doc, id, net, why);
            if (ok && even.refined) {
                // Each named face's name to its children (the faces it was subdivided into).
                std::map<int, dn::FaceLabel> labels;
                for (const auto& [f, l] : labelsBefore)
                    if (f >= 0 && size_t(f) < even.children.size())
                        for (int c : even.children[size_t(f)]) {
                            dn::FaceLabel x = l;
                            x.where = net.center(c), x.normal = net.normal(c);
                            labels[c] = x;
                        }
                m_doc.setFaceLabels(id, std::move(labels));
            }
            m_doc.endUndo();
            if (!ok) return subdFail(QString::fromStdString(why));
            if (even.refined)
                lines << QStringLiteral("SubD %1 subdivided %2 first (the same shape, %3 -> %4 faces) so the layer comes out even: the region "
                                        "is now %5 faces (its names follow).")
                             .arg(qint64(id))
                             .arg(even.refined == 1 ? QStringLiteral("once") : QStringLiteral("twice"))
                             .arg(even.facesBefore)
                             .arg(even.facesAfter)
                             .arg(even.region.size());
            lines << QStringLiteral("%1 of SubD %2 thickened by %3 %4 (%5 side faces added round it); the other faces are as they were%6.")
                         .arg(said).arg(qint64(id)).arg(num(t), side == u"in" ? QStringLiteral("inward") : QStringLiteral("outward")).arg(sides.size())
                         .arg(even.refined ? QStringLiteral(" (subdivided)") : QString());
            lines << QStringLiteral("the new surface over the region lies %1 from the old one (its rim creased; fitted over the whole region, "
                                    "the farthest places pulled in, not only at the control points).")
                         .arg(QString::fromStdString(m.text()));
            for (const QString& w : thickenWarnings) lines << QStringLiteral("warning: %1.").arg(w);
            if (m.samples && (m.min < 0.9 * t || m.max > 1.1 * t))
                lines << QStringLiteral("warning: the layer is not even: it runs %1 to %2 (farthest off near the rim, where the surface "
                                        "curves away, e.g. on a coarse box's rounded edge). For an even layer pick a region inside a flatter "
                                        "part, or give the SubD more faces there first (Subdivide, InsertEdge).")
                             .arg(num(m.min), num(m.max));
        }
    } else if (op == u"smooth") {
        const auto faces = facesFor(whereFaces, *o, req, QString(), whyQ, said);
        if (!faces) return subdFail(whyQ);
        std::vector<int> all = *faces;
        if (all.empty()) {
            for (size_t f = 0; f < net.faces.size(); ++f) all.push_back(int(f));
            said = QStringLiteral("all %1 faces").arg(all.size());
        }
        const size_t creasesBefore = net.creases.size();
        const double moved = dn::smoothFaces(net, all, std::clamp(req.value(QStringLiteral("rounds")).toInt(4), 0, 50), &why);
        if (moved < 0) return subdFail(QString::fromStdString(why));
        if (!put("[AI] intent smooth")) return subdFail(QString::fromStdString(why));
        lines << QStringLiteral("%1 of SubD %2 smoothed: %3 creases taken off, inner points relaxed (the farthest moved %4); the region's rim stayed.")
                     .arg(said).arg(qint64(id)).arg(int(creasesBefore - net.creases.size())).arg(num(moved));
    } else if (op == u"crease") {
        const bool on = req.value(QStringLiteral("on")).toBool(true);
        const double bevel = req.value(QStringLiteral("bevel")).toDouble(0);
        std::vector<std::pair<int, int>> edges;
        const dn::SubDNumbering n = dn::subdNumbering(*s);
        std::vector<int> idx;
        for (const auto& v : req.value(QStringLiteral("edges")).toArray()) idx.push_back(v.toInt(-1));
        QJsonObject where = req.value(QStringLiteral("where")).toObject();
        if (req.contains(QStringLiteral("group_border"))) where[QStringLiteral("group_border")] = req.value(QStringLiteral("group_border"));
        if (!where.isEmpty()) {
            const auto f = mcpWhereIndices(*o, int(dn::PartKind::Edge), where, whyQ);
            if (!f) return subdFail(whyQ);
            if (req.contains(QStringLiteral("edges"))) {
                std::vector<int> both;
                for (int i : idx)
                    if (std::find(f->begin(), f->end(), i) != f->end()) both.push_back(i);
                idx = both;
            } else {
                idx = *f;
            }
        }
        if (idx.empty()) return subdFail(QStringLiteral("No edges: give edges (list_edges), where= (e.g. {\"z\": 0} for the edges on the ground, {\"loop\": 12}) or group_border=\"name\"."));
        for (int i : idx) {
            if (i < 0 || i >= int(n.edges.size())) return subdFail(QStringLiteral("SubD %1 has no edge %2 (0-%3).").arg(qint64(id)).arg(i).arg(int(n.edges.size()) - 1));
            edges.push_back(n.edges[size_t(i)]);
        }
        const int changed = dn::creaseEdges(net, edges, on, bevel, &why);
        if (!changed && !why.empty()) return subdFail(QString::fromStdString(why));
        if (changed && !put("[AI] intent crease")) return subdFail(QString::fromStdString(why));
        const dn::SubDQuality q = dn::subdQuality(dn::partTopo(*m_doc.find(id)).value());
        lines << QStringLiteral("%1 edges of SubD %2 %3%4.")
                     .arg(idx.size()).arg(qint64(id))
                     .arg(on ? QStringLiteral("made hard (creased)") : QStringLiteral("made smooth"))
                     .arg(on && bevel > 0 ? QStringLiteral(", bevelled %1 wide first (%2 bevel sides creased: a hard edge with a soft band)").arg(num(bevel)).arg(changed)
                                         : QStringLiteral(" (%1 changed)").arg(changed));
        lines << QStringLiteral("edges now: %1 creased (hard), %2 smooth, %3 open; list_edges where={\"creased\": true} lists the hard ones.")
                     .arg(q.creased).arg(q.smooth).arg(q.open);
    } else if (op == u"grow") {
        const auto faces = facesFor(whereFaces, *o, req, QString(), whyQ, said);
        if (!faces) return subdFail(whyQ);
        if (faces->empty()) return subdFail(QStringLiteral("Give the faces to grow: group=, faces= or where=."));
        std::vector<ON_3dPoint> path;
        if (req.value(QStringLiteral("path")).isArray()) {
            for (const auto& v : req.value(QStringLiteral("path")).toArray()) {
                const auto p = pointOf(v);
                if (!p) return subdFail(QStringLiteral("path is a list of points [[x, y, z], ...]."));
                path.push_back(*p);
            }
        } else if (req.contains(QStringLiteral("curve"))) {
            const dn::Object* c = m_doc.find(dn::ObjectId(req.value(QStringLiteral("curve")).toDouble()));
            const auto* crv = c ? ON_Curve::Cast(c->geometry.get()) : nullptr;
            if (!crv) return subdFail(QStringLiteral("curve is a curve's id (get_scene)."));
            const int n = 64;
            for (int i = 0; i <= n; ++i) {
                path.push_back(crv->PointAt(crv->Domain().ParameterAt(double(i) / n)));  // growFaces steps it by length
            }
        } else if (req.contains(QStringLiteral("length"))) {
            const double len = req.value(QStringLiteral("length")).toDouble();
            const ON_3dPoint c0 = dn::facesCentre(net, *faces);
            path = {c0, c0 + len * dn::facesNormal(net, *faces)};
        } else {
            return subdFail(QStringLiteral("Give path=[[x, y, z], ...] (the first point where the region is: it is moved there), curve=ID, or length= (straight out)."));
        }
        const ON_3dPoint c0 = dn::facesCentre(net, *faces);
        const double startOff = path.empty() ? 0 : path.front().DistanceTo(c0);
        // Card 39J2: as ExtrudeSubD (39H2): grown inward (the path's first step against the region's normal) the rim is
        // inset first (inset=, Auto: a fifth of the faces' side) so the recess has a wall; warned when it has none, when the
        // path passes through the SubD's other faces, and when it has no length.
        QStringList growWarnings;
        {
            const ON_3dVector n0 = dn::facesNormal(net, *faces);
            ON_3dVector first = path.size() >= 2 ? path[1] - path[0] : ON_3dVector::ZeroVector;
            const double len = first.Length();
            double total = 0;
            for (size_t i = 1; i < path.size(); ++i) total += path[i].DistanceTo(path[i - 1]);
            const bool inward = len > 0 && first * n0 < 0;
            const double inset = req.contains(QStringLiteral("inset")) ? std::max(0.0, req.value(QStringLiteral("inset")).toDouble())
                                                                       : (inward ? 0.2 * dn::meanEdgeLength(net, *faces) : 0);
            if (!(total > 0)) growWarnings << QStringLiteral("the path has no length: the new faces have no height (zero thickness)");
            if (inward && !(inset > 0))
                growWarnings << QStringLiteral("grown inward with no inset: the rim has no wall (zero thickness; the smooth surface folds there); give inset=W");
            if (len > 0) {
                std::set<int> skip(faces->begin(), faces->end());
                for (size_t f = 0; f < net.faces.size(); ++f)
                    for (int v : net.faces[f])
                        for (int g : *faces)
                            if (std::find(net.faces[size_t(g)].begin(), net.faces[size_t(g)].end(), v) != net.faces[size_t(g)].end()) skip.insert(int(f));
                const double t = dn::netRayHit(net, c0, first / len, skip);
                if (t > 0 && t < total) growWarnings << QStringLiteral("the path passes through the SubD's other faces %1 along (self-intersecting); end it before that").arg(num(t));
            }
            if (inset > 0) {
                std::string note;
                dn::insetRegion(net, *faces, inset, &note);
                lines << QStringLiteral("rim inset %1 first (a ring of faces round the region)%2.").arg(num(inset), inward ? QStringLiteral(": it goes in, so the recess has a wall") : QString());
                if (!note.empty()) growWarnings << QString::fromStdString(note);
            }
        }
        ON_3dPoint end;
        const auto made = dn::growFaces(net, *faces, path, req.value(QStringLiteral("steps")).toInt(path.size() <= 2 ? 6 : std::min(16, int(path.size()) - 1)),
                                        req.value(QStringLiteral("scale")).toDouble(1), req.value(QStringLiteral("twist")).toDouble(0), &end, &why);
        if (made.empty()) return subdFail(QString::fromStdString(why));
        if (!put("[AI] intent grow")) return subdFail(QString::fromStdString(why));
        lines << QStringLiteral("%1 of SubD %2 grown along the path: %3 new faces; the region now ends at %4.")
                     .arg(said).arg(qint64(id)).arg(made.size()).arg(pt(end));
        if (startOff > 1e-6) lines << QStringLiteral("note: the path was moved %1 so it starts at the region's middle %2.").arg(num(startOff), pt(c0));
        for (const QString& w : growWarnings) lines << QStringLiteral("warning: %1.").arg(w);
    } else if (op == u"socket") {
        // Card 39J2 (docs/commands/batch39_plan.md): a cup / socket in end faces in one step: each region's rim inset by
        // wall=, the inside pushed in depth= (ExtrudeSubD Inset=wall -depth); through=true takes the floor out too (a
        // real hole, an open rim); wall=0 takes the end faces out (the end left open). Then its openings counted.
        const auto faces = facesFor(whereFaces, *o, req, QString(), whyQ, said);
        if (!faces) return subdFail(whyQ);
        if (faces->empty())
            return subdFail(QStringLiteral("Give the end faces: faces= (list_faces), group= or where= (e.g. where={\"normal\": [1, 0, 0], \"box\": {...}} "
                                           "for the faces at an arm's end; several ends at once make several sockets)."));
        // Card 39K-bug: only the end faces (at each region's end, facing out): a box round an end took its side faces
        // and an old cup's floor too, and the preview made a recess in each.
        std::vector<int> leftOut;
        const std::vector<int> ends = dn::socketEndFaces(net, *faces, &leftOut);
        if (ends.empty()) return subdFail(QStringLiteral("None of the %1 faces given is an end face (at the end, facing out).").arg(faces->size()));
        auto listed = [](const std::vector<int>& v) {
            QStringList s;
            for (int f : v) s << QString::number(f);
            return s.join(QStringLiteral(", "));
        };
        lines << QStringLiteral("end faces used: %1%2.").arg(listed(ends))
                     .arg(leftOut.empty() ? QString()
                                          : QStringLiteral("; left out %1 (not at the end or not facing out: side faces, an old cup's floor)").arg(listed(leftOut)));
        const double depth = req.value(QStringLiteral("depth")).toDouble(0);
        double wall = req.value(QStringLiteral("wall")).toDouble(-1);
        if (!req.contains(QStringLiteral("wall"))) wall = 0.2 * dn::meanEdgeLength(net, ends);  // as Inset=Auto
        const bool through = req.value(QStringLiteral("through")).toBool(false);
        if (wall > 0 && !(depth > 0)) return subdFail(QStringLiteral("depth is how deep the socket goes (more than 0); wall=0 leaves the end open instead."));
        const int before = dn::openingsOf(o->geometry).count();
        dn::FaceExtrudeReport rep;
        if (!dn::socketFaces(net, ends, std::max(0.0, wall), depth, through, rep, why)) return subdFail(QString::fromStdString(why));
        if (!put("[AI] intent socket")) return subdFail(QString::fromStdString(why));
        const int regions = rep.regions;
        if (wall > 0)
            lines << QStringLiteral("%1 of SubD %2: %3 %4, each rim inset %5 (the wall) and pushed in %6%7.")
                         .arg(said).arg(qint64(id)).arg(regions).arg(regions == 1 ? QStringLiteral("socket") : QStringLiteral("sockets"))
                         .arg(num(wall), num(depth))
                         .arg(through ? QStringLiteral("; the floor taken out (through: a hole in the surface, an open rim)") : QStringLiteral(" (a recess with a floor)"));
        else
            lines << QStringLiteral("%1 of SubD %2: the end faces taken out, %3 left open (a rim of zero thickness).")
                         .arg(said).arg(qint64(id)).arg(regions == 1 ? QStringLiteral("the end") : QStringLiteral("%1 ends").arg(regions));
        for (const auto& w : rep.warnings) lines << QStringLiteral("warning: %1.").arg(QString::fromStdString(w));
        if (const dn::Object* now = m_doc.find(id)) {
            const dn::OpeningsReport after = dn::openingsOf(now->geometry);
            lines << QStringLiteral("check openings: %1 (before: %2).").arg(QString::fromStdString(after.text())).arg(before);
        }
    } else if (op == u"bridge") {
        QString saidA, saidB;
        const auto a = facesFor(whereFaces, *o, req, QStringLiteral("from"), whyQ, saidA);
        if (!a) return subdFail(whyQ);
        const auto b = facesFor(whereFaces, *o, req, QStringLiteral("to"), whyQ, saidB);
        if (!b) return subdFail(whyQ);
        // Card 39K-bug: segments as a number or a numeric string ("3"); anything else refused (it fell back to 2 unsaid:
        // "3" and 2.5 both made 2 rows).
        int segments = 2;
        if (req.contains(QStringLiteral("segments"))) {
            const QJsonValue sv = req.value(QStringLiteral("segments"));
            bool okNum = false;
            const double s = sv.isDouble() ? sv.toDouble() : sv.toString().trimmed().toDouble(&okNum);
            if ((!sv.isDouble() && !okNum) || !(s >= 1 && s <= 32) || std::fabs(s - std::round(s)) > 1e-9)
                return subdFail(QStringLiteral("segments is a whole number of rows of faces along the bridge, 1 to 32 (not %1).")
                                    .arg(sv.isDouble() ? QString::number(sv.toDouble()) : sv.toString()));
            segments = int(std::lround(s));
        }
        const auto made = dn::bridgeRegions(net, *a, *b, segments, &why);
        if (made.empty()) return subdFail(QString::fromStdString(why));
        if (!put("[AI] intent bridge")) return subdFail(QString::fromStdString(why));
        lines << QStringLiteral("%1 and %2 of SubD %3 taken out and bridged by %4 faces: %5 %6 of %7 round the opening (segments=%5).")
                     .arg(saidA, saidB).arg(qint64(id)).arg(made.size()).arg(segments)
                     .arg(segments == 1 ? QStringLiteral("row") : QStringLiteral("rows")).arg(made.size() / size_t(std::max(1, segments)));
    } else {
        return subdFail(QStringLiteral("Unknown SubD op %1.").arg(op));
    }
    const dn::Object* now = m_doc.find(id);
    if (now) {
        const auto* sd = ON_SubD::Cast(now->geometry.get());
        lines << QStringLiteral("box before %1; after %2; closed: %3.")
                     .arg(boxText(before), boxText(dn::objectBox(m_doc, *now)), sd && sd->IsSolid() ? QStringLiteral("yes") : QStringLiteral("no"));
        const auto groups = dn::faceGroups(*now);
        if (!groups.empty()) {
            QStringList g;
            for (const auto& [name, count] : groups) g << QStringLiteral("%1 (%2 faces)").arg(QString::fromStdString(name)).arg(count);
            lines << QStringLiteral("face groups: %1.").arg(g.join(QStringLiteral(", ")));
        }
        // Batch 35 (34A's numbers): the seams of its NURBS form, as check continuity measures a SubD.
        if (op == u"thicken" || op == u"crease")
            lines << QStringLiteral("check continuity (its NURBS form, ToNURBS): %1.")
                         .arg(QString::fromStdString(dn::subdNurbsContinuity(now->geometry, m_doc.absoluteTolerance()).text()));
        if (req.contains(QStringLiteral("symmetry"))) {
            std::string planeSaid;
            const auto plane = dn::objectMirrorPlane(toCoreValue(req.value(QStringLiteral("symmetry"))), pointsBefore,
                                                     sd ? dn::subdSymmetry(*sd) : ON_Symmetry::Unset, &planeSaid);
            if (plane && sd) {
                const auto pts = dn::subdControlPoints(*sd);
                ON_BoundingBox box;
                for (const auto& p : pts) box.Set(p, box.IsValid());
                lines << QStringLiteral("symmetry across %1: %2.")
                             .arg(QString::fromStdString(planeSaid), QString::fromStdString(dn::symmetryOf(pts, *plane, 1e-6 * box.Diagonal().Length()).text()));
            }
        }
    }
    say(QStringLiteral("[AI] intent %1 on SubD %2").arg(op).arg(qint64(id)));  // i18n: as is (the channel's own lines are English)
    return {{"ok", true}, {"id", qint64(id)}, {"result", QJsonArray::fromStringList(lines)}};
}

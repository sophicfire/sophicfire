// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A (docs/commands/batch63_pattern_cloth.md): the window's side of pattern pieces and seams (core/Pattern.h).
// - MCP's `cloth` tool (cmd "cloth"): op=list | add_panel | segment | seam | pin | arrange | set; each change one undo
//   step marked [AI]. Pieces, segments and seams by name. Card 63B: sim, status; card 63C: bake, stretch, patterns_out.
// - PatternView: the Top viewport becomes the pattern view (only the 版片 layer, drawn and picked), beside the
//   Perspective viewport (all but the 版片 layer: the pieces' 3D placements); again: back to four views.
// - The overlay in every viewport: segment colours, seams in one colour on both sides (yellow when their lengths differ),
//   the direction marks and names.
#include <cmath>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>

#include "Language.h"
#include "MainWindow.h"
#include "PatternOverlayPaint.h"
#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/Cloth.h"
#include "core/ClothOut.h"
#include "core/CurveMath.h"
#include "core/Fabric.h"
#include "core/ObjectInfo.h"
#include "core/Pattern.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue infoJson(const dn::Info& info)
{
    const QByteArray j = QByteArray::fromStdString("[" + info.json() + "]");
    return QJsonDocument::fromJson(j).array().at(0);
}

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() < 2) return std::nullopt;
    return ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0);
}

}  // namespace

QJsonObject MainWindow::mcpClothRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    auto state = [&](const QString& said) {
        QJsonObject o{{"ok", true}, {"state", infoJson(dn::patternInfo(m_doc))}};
        if (!said.isEmpty()) o["said"] = said;
        return o;
    };
    if (op == u"list") return state({});
    std::string why;
    QString said;
    bool ok = false;
    auto change = [&](const QString& name, const std::function<bool()>& f) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo(("[AI] cloth " + name).toStdString());
        ok = f();
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    };
    auto pieceArg = [&](const char* key) -> const dn::Object* {
        const QString n = req.value(QLatin1String(key)).toString();
        const dn::Object* o = dn::pieceNamed(m_doc, n.toStdString());
        if (!o) {
            std::string names;
            for (const dn::Object* p : dn::pieceObjects(m_doc)) names += (names.empty() ? "" : ", ") + p->pattern->name;
            why = "No pattern piece \"" + n.toStdString() + "\"" + (names.empty() ? " (there are none: op=add_panel)." : " (pieces: " + names + ").");
        }
        return o;
    };
    auto side = [&](const QString& ref, dn::SeamSide& out) {
        dn::ObjectId piece = 0;
        int seg = 0;
        if (!dn::parseSegmentRef(m_doc, ref.toStdString(), piece, seg, &why)) return false;
        out = {m_doc.find(piece)->uuid, seg};
        return true;
    };

    if (op == u"add_panel") {
        const std::string name = req.value(QStringLiteral("name")).toString().toStdString();
        change(QStringLiteral("add_panel"), [&] {
            dn::ObjectId id = 0;
            if (req.contains(QStringLiteral("id"))) {
                id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
            } else {
                // Its middle: given, or right of the pieces there are.
                ON_3dPoint at(0, 0, 0);
                if (auto p = pointOf(req.value(QStringLiteral("at")))) {
                    at = *p;
                } else {
                    ON_BoundingBox b;
                    for (const dn::Object* o : dn::pieceObjects(m_doc)) b.Union(o->geometry->BoundingBox());
                    if (b.IsValid()) at = ON_3dPoint(b.m_max.x, b.Center().y, b.m_min.z);
                }
                ON_Polyline poly;
                std::unique_ptr<ON_Curve> curve;
                if (req.contains(QStringLiteral("rect"))) {
                    const QJsonArray r = req.value(QStringLiteral("rect")).toArray();
                    const double w = r.at(0).toDouble(), h = r.size() > 1 ? r.at(1).toDouble() : w;
                    if (!(w > 0 && h > 0)) return why = "rect is [width, height], both more than 0.", false;
                    if (!req.contains(QStringLiteral("at")) && !dn::pieceObjects(m_doc).empty()) at.x += 0.6 * w + 20;
                    poly.Append(at + ON_3dVector(-w / 2, -h / 2, 0));
                    poly.Append(at + ON_3dVector(w / 2, -h / 2, 0));
                    poly.Append(at + ON_3dVector(w / 2, h / 2, 0));
                    poly.Append(at + ON_3dVector(-w / 2, h / 2, 0));
                    poly.Append(poly[0]);
                    curve = std::make_unique<ON_PolylineCurve>(poly);
                } else if (req.contains(QStringLiteral("ellipse"))) {
                    const QJsonArray r = req.value(QStringLiteral("ellipse")).toArray();
                    const double rx = r.at(0).toDouble(), ry = r.size() > 1 ? r.at(1).toDouble() : rx;
                    if (!(rx > 0 && ry > 0)) return why = "ellipse is [rx, ry], both more than 0.", false;
                    if (!req.contains(QStringLiteral("at")) && !dn::pieceObjects(m_doc).empty()) at.x += rx + 20;
                    ON_Ellipse e(ON_Plane(at, ON_3dVector::XAxis, ON_3dVector::YAxis), rx, ry);
                    auto nc = std::make_unique<ON_NurbsCurve>();
                    e.GetNurbForm(*nc);
                    curve = std::move(nc);
                } else if (req.contains(QStringLiteral("points"))) {
                    const QJsonArray pts = req.value(QStringLiteral("points")).toArray();
                    for (const auto& v : pts)
                        if (auto p = pointOf(v)) poly.Append(at + ON_3dVector(p->x, p->y, 0));
                    if (poly.Count() < 3) return why = "points needs three corners or more ([[x,y], ...]).", false;
                    poly.Append(poly[0]);
                    curve = std::make_unique<ON_PolylineCurve>(poly);
                } else {
                    return why = "add_panel needs id= (a closed planar curve), rect=[w,h], ellipse=[rx,ry] or points=[[x,y],...].", false;
                }
                id = m_doc.add(*curve, dn::patternLayer(m_doc));
                if (!id) return why = "The curve could not be made.", false;
            }
            std::string given;
            if (!dn::makePiece(m_doc, id, name, &why, &given)) return false;
            said = QStringLiteral("piece %1 is object %2").arg(q(given)).arg(qint64(id));
            return true;
        });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] cloth add_panel: %1").arg(said));  // i18n: as is
        return state(said);
    }

    if (op == u"segment") {
        const dn::Object* o = pieceArg("piece");
        if (!o) return fail(q(why));
        const dn::ObjectId id = o->id;
        if (req.contains(QStringLiteral("split"))) {
            const auto at = pointOf(req.value(QStringLiteral("split")));
            if (!at) return fail(QStringLiteral("split is a point [x,y,z] on the piece."));
            std::string made;
            change(QStringLiteral("segment"), [&] { return dn::splitSegment(m_doc, id, *at, &why, &made); });
            if (!ok) return fail(q(why));
            said = QStringLiteral("split: the new segment is %1").arg(q(made));
        } else if (req.contains(QStringLiteral("segment"))) {
            QString ref = req.value(QStringLiteral("segment")).toString();
            if (!ref.contains(QLatin1Char('.'))) ref = q(o->pattern->name) + QLatin1Char('.') + ref;
            dn::SeamSide s;
            if (!side(ref, s)) return fail(q(why));
            const std::string name = req.value(QStringLiteral("name")).toString().toStdString();
            change(QStringLiteral("segment"), [&] { return dn::renameSegment(m_doc, id, s.segment, name, &why); });
            if (!ok) return fail(q(why));
            said = QStringLiteral("%1 is now %2.%3").arg(ref, q(o->pattern->name), q(name));
        } else {
            return fail(QStringLiteral("segment: split=[x,y,z] adds a split point; segment=\"seg2\" name=\"领口\" renames one."));
        }
        return state(said);
    }

    if (op == u"seam") {
        if (req.contains(QStringLiteral("seam"))) {
            const std::string name = req.value(QStringLiteral("seam")).toString().toStdString();
            dn::SeamEdit e;
            if (req.contains(QStringLiteral("reversed"))) e.reversed = req.value(QStringLiteral("reversed")).toBool();
            if (req.contains(QStringLiteral("strength"))) e.strength = req.value(QStringLiteral("strength")).toDouble();
            if (req.contains(QStringLiteral("kind"))) e.kind = req.value(QStringLiteral("kind")).toString().toStdString();
            e.remove = req.value(QStringLiteral("remove")).toBool();
            change(QStringLiteral("seam"), [&] { return dn::editSeam(m_doc, name, e, &why); });
            if (!ok) return fail(q(why));
            said = e.remove ? QStringLiteral("%1 removed").arg(q(name)) : QStringLiteral("%1 changed").arg(q(name));
            return state(said);
        }
        dn::SeamSide a;
        if (!side(req.value(QStringLiteral("a")).toString(), a)) return fail(q(why));
        std::vector<dn::SeamSide> b;
        QStringList refs;
        if (req.value(QStringLiteral("b")).isArray())
            for (const auto& v : req.value(QStringLiteral("b")).toArray()) refs << v.toString();
        else refs << req.value(QStringLiteral("b")).toString();
        for (const QString& r : refs) {
            dn::SeamSide s;
            if (!side(r, s)) return fail(q(why));
            b.push_back(s);
        }
        dn::SeamOptions opt;
        opt.reversed = req.value(QStringLiteral("reversed")).toBool();
        opt.strength = req.value(QStringLiteral("strength")).toDouble(1);
        opt.kind = req.value(QStringLiteral("kind")).toString(QStringLiteral("plain")).toStdString();
        opt.name = req.value(QStringLiteral("name")).toString().toStdString();
        std::string name;
        change(QStringLiteral("seam"), [&] { return dn::addSeam(m_doc, a, b, opt, &why, &name); });
        if (!ok) return fail(q(why));
        const auto at = dn::seamNamed(m_doc, name);
        const dn::SeamCheck c = dn::checkSeam(m_doc, *at->seam);
        said = QStringLiteral("%1 made: %2%3").arg(q(name), q(c.words),
                                                   c.mismatch ? QStringLiteral(" (the lengths differ more than 5%: shown yellow; check the segments)") : QString());
        say(QStringLiteral("[AI] cloth seam: %1").arg(said));  // i18n: as is
        return state(said);
    }

    if (op == u"pin") {
        const dn::Object* o = pieceArg("piece");
        if (!o) return fail(q(why));
        const dn::ObjectId id = o->id;
        if (req.value(QStringLiteral("remove")).isString()) {
            const std::string pin = req.value(QStringLiteral("remove")).toString().toStdString();
            change(QStringLiteral("pin"), [&] {
                return dn::setPieceProperties(m_doc, id, [&](dn::PatternPiece& p) {
                    p.pins.erase(std::remove_if(p.pins.begin(), p.pins.end(), [&](const dn::PatternPin& x) { return x.name == pin; }), p.pins.end());
                });
            });
            said = QStringLiteral("%1 removed").arg(q(pin));
        } else {
            const auto at = pointOf(req.value(QStringLiteral("at")));
            if (!at) return fail(QStringLiteral("pin: at=[x,y,z] where it holds the piece."));
            std::string name;
            change(QStringLiteral("pin"), [&] { return dn::addPin(m_doc, id, *at, &why, &name); });
            said = QStringLiteral("%1 on %2").arg(q(name), q(m_doc.find(id)->pattern->name));
            // Card 63D: which point of the cloth it will take hold of (the one nearest the pin, where the piece is placed).
            const dn::Object* piece = m_doc.find(id);
            const dn::Object* proxy = piece ? dn::proxyOf(m_doc, *piece) : nullptr;
            const ON_Curve* edge = proxy ? ON_Curve::Cast(proxy->geometry.get()) : nullptr;
            double t = 0;
            ON_Plane pl;
            if (ok && edge && edge->IsPlanar(&pl, 1e-6)) {
                t = dn::closestParameter(*edge, *at);
                const ON_3dPoint c = edge->PointAt(t), f = pl.ClosestPointTo(*at);
                said += QStringLiteral(": when the cloth is draped it takes hold of the cloth point nearest [%1, %2, %3]; where the piece is "
                                       "placed its plane is %4 away (at [%5, %6, %7]) and its edge %8 away (at [%9, %10, %11]). To pin a corner, put "
                                       "the pin where that corner is placed, or place the piece so the corner is near the pin.")
                            .arg(at->x, 0, 'g', 6).arg(at->y, 0, 'g', 6).arg(at->z, 0, 'g', 6)
                            .arg(at->DistanceTo(f), 0, 'g', 4).arg(f.x, 0, 'g', 6).arg(f.y, 0, 'g', 6).arg(f.z, 0, 'g', 6)
                            .arg(at->DistanceTo(c), 0, 'g', 4).arg(c.x, 0, 'g', 6).arg(c.y, 0, 'g', 6).arg(c.z, 0, 'g', 6);
            }
        }
        if (!ok) return fail(q(why));
        return state(said);
    }

    if (op == u"arrange") {
        std::vector<dn::ObjectId> ids;
        if (req.contains(QStringLiteral("pieces"))) {
            for (const auto& v : req.value(QStringLiteral("pieces")).toArray()) {
                const dn::Object* o = dn::pieceNamed(m_doc, v.toString().toStdString());
                if (!o) return fail(QStringLiteral("No pattern piece \"%1\".").arg(v.toString()));
                ids.push_back(o->id);
            }
        } else {
            for (const dn::Object* o : dn::pieceObjects(m_doc)) ids.push_back(o->id);
        }
        const dn::ObjectId around = dn::ObjectId(req.value(QStringLiteral("around")).toDouble(0));
        const double gap = req.value(QStringLiteral("gap")).toDouble(50);
        std::string words;
        change(QStringLiteral("arrange"), [&] { return dn::arrangeAround(m_doc, ids, around, gap, &why, &words); });
        if (!ok) return fail(q(why));
        said = QStringLiteral("arranged: %1").arg(q(words));
        return state(said);
    }

    // Card 63D: one piece placed in 3D by name (its middle, which way its front faces, which way its 2D up goes).
    if (op == u"place") {
        const dn::Object* o = pieceArg("piece");
        if (!o) return fail(q(why));
        const dn::ObjectId id = o->id;
        const auto at = pointOf(req.value(QStringLiteral("at")));
        if (!at) return fail(QStringLiteral("place: at=[x,y,z] (the piece's middle in 3D), normal=[x,y,z] (its front; default [0,0,1], lying flat) and up=[x,y,z] (where its 2D +y goes; default [0,1,0], or [0,0,1] when standing)."));
        const ON_3dVector normal = pointOf(req.value(QStringLiteral("normal"))).value_or(ON_3dPoint(0, 0, 1)) - ON_3dPoint::Origin;
        ON_3dVector up = ON_3dVector::UnsetVector;
        if (auto u = pointOf(req.value(QStringLiteral("up")))) up = *u - ON_3dPoint::Origin;
        else if (std::fabs(normal.z) < 0.7 * normal.Length()) up = ON_3dVector::ZAxis;  // standing: its up is up
        std::string words;
        change(QStringLiteral("place"), [&] { return dn::placePiece(m_doc, id, *at, normal, up, &why, &words); });
        if (!ok) return fail(q(why));
        return state(q(words));
    }

    if (op == u"set") {
        if (req.contains(QStringLiteral("params"))) {
            const QJsonObject p = req.value(QStringLiteral("params")).toObject();
            change(QStringLiteral("set"), [&] {
                dn::ClothParams c = dn::clothParams(m_doc);
                for (auto it = p.begin(); it != p.end(); ++it) {
                    const QString k = it.key();
                    const double v = it.value().toDouble();
                    if (k == u"meshDensity") c.meshDensity = v;
                    else if (k == u"seamStrength") c.seamStrength = v;
                    else if (k == u"stiffness") c.stiffness = v;
                    else if (k == u"damping") c.damping = v;
                    else return why = "Unknown parameter " + k.toStdString() + " (meshDensity, seamStrength, stiffness, damping).", false;
                }
                dn::setClothParams(m_doc, c);
                return true;
            });
            if (!ok) return fail(q(why));
            if (!req.contains(QStringLiteral("piece"))) return state(QStringLiteral("parameters set"));
        }
        const dn::Object* o = pieceArg("piece");
        if (!o) return fail(q(why));
        const dn::ObjectId id = o->id;
        const QString kind = req.value(QStringLiteral("kind")).toString();
        if (!kind.isEmpty() && kind != u"cloth" && kind != u"rigid") return fail(QStringLiteral("kind is cloth or rigid."));
        if (req.contains(QStringLiteral("shrink"))) {
            const double s = req.value(QStringLiteral("shrink")).toDouble();
            if (s < 0.6 || s > 1.4) return fail(QStringLiteral("shrink is from 0.6 (shrinks) to 1.4 (grows)."));
        }
        // Card 68A: a fabric preset by id or name ("" or "none" clears it).
        std::optional<std::string> fabric;
        if (req.contains(QStringLiteral("fabric"))) {
            const QString f = req.value(QStringLiteral("fabric")).toString();
            if (f.isEmpty() || f.toLower() == u"none") fabric = std::string();
            else if (const dn::garment::Fabric* fp = dn::garment::findFabric(f.toStdString())) fabric = fp->id;
            else return fail(QStringLiteral("no fabric preset \"%1\" (presets: %2, or none).").arg(f, q(dn::garment::fabricIds())));
        }
        change(QStringLiteral("set"), [&] {
            if (req.contains(QStringLiteral("name")) && !dn::renamePiece(m_doc, id, req.value(QStringLiteral("name")).toString().toStdString(), &why)) return false;
            return dn::setPieceProperties(m_doc, id, [&](dn::PatternPiece& p) {
                if (!kind.isEmpty()) p.rigid = kind == u"rigid";
                if (req.contains(QStringLiteral("shrink"))) p.shrink = req.value(QStringLiteral("shrink")).toDouble();
                if (req.contains(QStringLiteral("force"))) p.force = req.value(QStringLiteral("force")).toDouble();
                if (req.contains(QStringLiteral("thickness"))) p.thickness = req.value(QStringLiteral("thickness")).toDouble();
                if (req.contains(QStringLiteral("corners"))) p.cornerDegrees = req.value(QStringLiteral("corners")).toDouble();
                if (fabric) p.fabric = *fabric;
                if (req.contains(QStringLiteral("color"))) {
                    const QColor c(req.value(QStringLiteral("color")).toString());
                    if (c.isValid()) p.color = ON_Color(c.red(), c.green(), c.blue());
                }
                if (req.contains(QStringLiteral("grain"))) {
                    const QJsonValue g = req.value(QStringLiteral("grain"));
                    if (g.isString() && g.toString() == u"auto") p.grain.reset();
                    else p.grain = g.isString() ? g.toString().toDouble() : g.toDouble();
                }
            }, &why);
        });
        if (!ok) return fail(q(why));
        return state(QStringLiteral("%1 set").arg(q(m_doc.find(id)->pattern->name)));
    }
    // Card 63B: the cloth solved headless (to rest or N steps), kept as one undo step; and its status.
    if (op == u"sim") {
        dn::ClothRunOptions o;
        o.params = dn::clothParams(m_doc);
        if (req.contains(QStringLiteral("floor"))) o.floor = req.value(QStringLiteral("floor")).toBool(true);
        if (req.contains(QStringLiteral("floor_height"))) o.floorZ = req.value(QStringLiteral("floor_height")).toDouble();
        if (req.contains(QStringLiteral("pressure"))) o.pressure = std::clamp(req.value(QStringLiteral("pressure")).toDouble(), 0.0, 10.0);
        o.fromLast = req.value(QStringLiteral("from_last")).toBool();  // card 63D: go on from the kept cloth
        o.selfCollide = req.value(QStringLiteral("self_collide")).toBool(true);  // card 68A
        if (req.contains(QStringLiteral("obstacles"))) {
            o.collideAll = false;
            for (const auto& v : req.value(QStringLiteral("obstacles")).toArray()) o.obstacles.push_back(dn::ObjectId(v.toDouble()));
        }
        const long long steps = req.value(QStringLiteral("steps")).toVariant().toLongLong();
        const double seconds = std::clamp(req.value(QStringLiteral("seconds")).toDouble(60), 0.1, 120.0);
        const bool keep = req.value(QStringLiteral("keep")).toBool(true);
        dn::ClothSimRun r;
        change(QStringLiteral("sim"), [&] {
            r = dn::runCloth(m_doc, o, steps, seconds, keep);
            if (!r.ok) why = r.why;
            return r.ok && keep;
        });
        if (!r.ok) return fail(q(why));
        QJsonObject out{{"ok", true}, {"sim", infoJson(dn::clothRunInfo(r))}};
        return out;
    }
    if (op == u"status") {
        QJsonObject st = infoJson(dn::clothResultsInfo(m_doc)).toObject();
        const bool running = m_runner.active() && m_runner.runningName() == "ClothSim";
        st["running"] = running;
        if (running) st["readout"] = q(m_runner.preview(ON_3dPoint::UnsetPoint).readout);
        return QJsonObject{{"ok", true}, {"status", st}};
    }
    // Card 63C: the shape set (SubD or NURBS, thickened), the stretch map, patterns out (and DXF).
    if (op == u"bake") {
        dn::ClothBakeOptions o;
        o.nurbs = req.value(QStringLiteral("output")).toString().toLower() == u"nurbs";
        o.thickness = req.value(QStringLiteral("thickness")).toBool(false);
        o.redrape = req.value(QStringLiteral("redrape")).toBool(false);
        o.run.params = dn::clothParams(m_doc);
        if (req.contains(QStringLiteral("floor"))) o.run.floor = req.value(QStringLiteral("floor")).toBool(true);
        if (req.contains(QStringLiteral("floor_height"))) o.run.floorZ = req.value(QStringLiteral("floor_height")).toDouble();
        if (req.contains(QStringLiteral("pressure"))) o.run.pressure = std::clamp(req.value(QStringLiteral("pressure")).toDouble(), 0.0, 10.0);
        o.seconds = std::clamp(req.value(QStringLiteral("seconds")).toDouble(60), 0.1, 120.0);
        dn::ClothBakeResult r;
        change(QStringLiteral("bake"), [&] {
            r = dn::bakeCloth(m_doc, o);
            if (!r.ok) why = r.why;
            return r.ok;
        });
        if (!ok) return fail(q(why));
        return QJsonObject{{"ok", true}, {"bake", infoJson(dn::clothBakeInfo(r))}};
    }
    if (op == u"stretch") {
        std::optional<bool> on;
        if (req.contains(QStringLiteral("on"))) on = req.value(QStringLiteral("on")).toBool(true);
        std::vector<dn::ObjectId> ids;
        for (const auto& v : req.value(QStringLiteral("objects")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
        dn::ClothStretchRun r;
        change(QStringLiteral("stretch"), [&] {
            r = dn::setClothStretchMap(m_doc, ids, on);
            if (r.shown + r.hidden == 0) why = r.words;
            return r.shown + r.hidden > 0;
        });
        if (!ok) return fail(q(why));
        return QJsonObject{{"ok", true}, {"said", q(r.words)}, {"max_stretch", r.max}, {"mean_stretch", r.mean}};
    }
    if (op == u"patterns_out") {
        dn::PatternsOutOptions o;
        o.allowance = req.value(QStringLiteral("allowance")).toDouble(10);
        o.notches = req.value(QStringLiteral("notches")).toBool(true);
        std::vector<dn::ObjectId> from;
        for (const auto& v : req.value(QStringLiteral("from")).toArray()) from.push_back(dn::ObjectId(v.toDouble()));
        const bool keep = req.value(QStringLiteral("keep")).toBool(true);
        const QString path = req.value(QStringLiteral("path")).toString();
        if (!path.isEmpty() && !path.endsWith(QStringLiteral(".dxf"), Qt::CaseInsensitive)) return fail(QStringLiteral("path is a .dxf file."));
        dn::PatternsOutResult r;
        change(QStringLiteral("patterns_out"), [&] {
            r = dn::patternsOut(m_doc, from, o, keep);
            if (!r.ok) why = r.why;
            return r.ok && keep;
        });
        if (!r.ok) return fail(q(why));
        QJsonObject out{{"ok", true}, {"patterns", infoJson(dn::patternsOutInfo(r))}};
        if (!path.isEmpty()) {
            std::string werr;
            if (!dn::writePatternsDxf(r, path.toStdString(), m_doc.units(), &werr)) return fail(q(werr));
            // Read back: what the file holds.
            QFile f(path);
            if (f.open(QIODevice::ReadOnly)) {
                const dn::DxfCount c = dn::countDxf(f.readAll().toStdString());
                out["dxf"] = QJsonObject{{"path", path}, {"polylines", c.polylines}, {"lines", c.lines}, {"texts", c.texts}, {"complete", c.ok}};
            }
        }
        return out;
    }
    return fail(QStringLiteral("Unknown op %1: list, add_panel, segment, seam, pin, arrange, set, sim, status, bake, stretch, patterns_out.").arg(op));
}

bool MainWindow::togglePatternView(std::optional<bool> on)
{
    if (m_viewports.size() < 2) return false;
    const bool want = on.value_or(!m_patternView);
    ViewportWidget* pattern = m_viewports[0];  // Top
    ViewportWidget* model = m_viewports[1];    // Perspective
    m_patternView = want;
    if (!want) {
        for (auto* v : m_viewports) v->setPatternRole(0);
        m_layout.fourView();
        m_maximized = nullptr;
        applyLayout();
        say(qtr("Four views again."));
        return true;
    }
    m_layout.fourView();
    m_layout.closed = {false, false, true, true};
    m_maximized = nullptr;
    applyLayout();
    pattern->setNamedView(QStringLiteral("Top"));
    pattern->setPatternRole(1);
    model->setPatternRole(2);
    for (int i = 2; i < m_viewports.size(); ++i) m_viewports[i]->setPatternRole(0);
    ON_BoundingBox flat, placed;
    for (const dn::Object* o : dn::pieceObjects(m_doc)) {
        flat.Union(o->geometry->BoundingBox());
        if (const dn::Object* proxy = dn::proxyOf(m_doc, *o)) placed.Union(proxy->geometry->BoundingBox());
    }
    if (flat.IsValid()) pattern->zoomTo(flat);
    if (placed.IsValid()) {
        for (const dn::Object& o : m_doc.objects())
            if (o.geometry && !o.pattern && m_doc.isVisible(o)) placed.Union(dn::objectBox(m_doc, o));
        model->zoomTo(placed);
    }
    activateViewport(pattern);
    say(qtr("Pattern view: the pieces flat (only the 版片 layer) beside their 3D placements; PatternView again for four views."));
    return true;
}

void MainWindow::installPatternPainter()
{
    // One painter for every window (each new window installs it again): it paints with the window the viewport shows,
    // not with `this`. Capturing `this` crashed (2026-12-06, twice): a second window installed it, was closed, and the
    // first window's viewports read the closed window's freed document.
    ViewportWidget::setPatternPainter([](const ViewportWidget* vp, QPainter& p) {
        if (const MainWindow* w = MainWindow::showing(vp)) w->paintPatterns(vp, p);
    });
}

void MainWindow::paintPatterns(const ViewportWidget* vp, QPainter& p) const
{
    if (dn::pieceObjects(m_doc).empty()) return;
    const int role = vp->patternRole();
    const dn::PatternOverlay ov = dn::patternOverlay(m_doc, role);
    paintPatternOverlay(p, ov, [vp](const ON_3dPoint& w) { return vp->worldToScreen(w); }, role != 2 || m_patternView);
    if (role == 1) {  // the pattern view says what it is
        p.save();
        QFont f = p.font();
        f.setPixelSize(12);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(70, 90, 130));
        p.drawText(QRectF(0, 4, vp->width() - 10, 20), Qt::AlignRight | Qt::AlignVCenter, qtr("Pattern (版片)"));
        p.restore();
    }
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39L (docs/commands/batch39_plan.md): the window's side of the part structure (McpStructure.h).
#include "McpStructure.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

#include <QJsonArray>
#include <QJsonDocument>

#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/ObjectInfo.h"
#include "core/PartStructure.h"
#include "core/Storyboard.h"  // card 39X2
#include "opennurbs.h"

namespace {

dn::json::Value toCore(const QJsonValue& v)
{
    const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    auto parsed = dn::json::parse(text.toStdString());
    return parsed && !parsed->items.empty() ? parsed->items.front() : dn::json::Value();
}

QJsonValue fromCore(const dn::json::Value& v)
{
    dn::json::Value wrap = dn::json::Value::array();
    wrap.push(v);
    return QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(wrap))).array().at(0);
}

QJsonArray lines(const std::vector<std::string>& l)
{
    QJsonArray a;
    for (const std::string& s : l) a.append(QString::fromStdString(s));
    return a;
}

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }

// Card 39X2: a plan's structure level with a strategy updates the storyboard kept with the model: its kind, symmetry,
// approach and why; and, when it has no frames yet, one frame a step (from the same source). A storyboard's frames are
// not replaced: they are the user's and the AI's drawn plan.
void syncStoryboard(dn::Document& doc, const dn::PartStructure& s)
{
    if (!s.strategy.given && s.kind.empty()) return;
    dn::board::Board b;
    bool found = false;
    const std::string text = dn::documentTextValue(doc, dn::board::kStoryboardKey, &found);
    if (found && !text.empty())
        if (const auto v = dn::json::parse(text))
            if (auto r = dn::board::readBoard(*v, nullptr)) b = *r;
    if (!s.kind.empty()) b.kind = s.kind;
    if (s.symmetry.given) {
        const dn::json::Value sym = dn::partStructureJson(s).get("symmetry") ? *dn::partStructureJson(s).get("symmetry") : dn::json::Value();
        b.symmetry = sym.isString() ? sym.s : sym.isObject() ? sym.str("plane") + (sym.get("at") ? "=" + dn::json::write(*sym.get("at")) : std::string()) : b.symmetry;
    }
    if (s.strategy.given) {
        b.approach = s.strategy.approach;
        b.why = s.strategy.why;
        b.source = s.strategy.source;
        if (b.frames.empty())
            for (const std::string& step : s.strategy.steps) {
                dn::board::Frame f;
                f.title = step;
                f.source = s.strategy.source;
                b.frames.push_back(f);
            }
        if (b.state == "empty") b.state = "draft";
    }
    ++b.revision;
    dn::setDocumentText(doc, dn::board::kStoryboardKey, dn::json::write(dn::board::boardJson(b)));
}

std::optional<dn::PartStructure> stored(const dn::Document& doc)
{
    bool found = false;
    const std::string text = dn::documentTextValue(doc, dn::kStructureKey, &found);
    if (!found || text.empty()) return std::nullopt;
    const auto v = dn::json::parse(text);
    if (!v) return std::nullopt;
    return dn::readPartStructure(*v, nullptr);
}

// Which objects are which part: the client's own list (map), else the part the object carries (DNURBS.Part, which
// follows it through booleans), else its name. Name-matched curves count only for a part with nothing else (the profile
// a step left beside its solid is not the part).
struct Mapping {
    std::map<std::string, std::vector<long long>> ids;  // by part
    dn::PartObjects boxes;
    std::vector<std::string> stray;  // objects carrying a part the structure does not have
    std::vector<long long> unparted;
    std::map<long long, std::string> partOf;  // for the answer: "#3 leg"
    std::map<long long, bool> byName;          // matched by name only (not yet carrying it)
    double diag = 0;
};

Mapping mapObjects(const dn::Document& doc, const dn::PartStructure& s, const std::map<long long, std::string>& given)
{
    Mapping m;
    std::map<std::string, std::vector<const dn::Object*>> named, namedCurves;
    auto add = [&](const std::string& part, const dn::Object& o, bool byName) {
        m.ids[part].push_back(o.id);
        const ON_BoundingBox b = dn::objectBox(doc, o);
        dn::PartBox pb;
        pb.id = o.id;
        if (b.IsValid())
            for (int k = 0; k < 3; ++k) pb.min[k] = b.m_min[k], pb.max[k] = b.m_max[k];
        m.boxes[part].push_back(pb);
        m.partOf[o.id] = m.partOf.count(o.id) ? m.partOf[o.id] + "; " + part : part;
        if (byName) m.byName[o.id] = true;
    };
    for (const dn::Object& o : doc.objects()) {
        if (!o.geometry || !ON_UuidIsNil(o.space)) continue;
        if (o.reference) continue;  // card 39N: a reference mesh is not one of the parts, nor an object in no part
        if (const auto g = given.find(o.id); g != given.end()) {
            if (const dn::StructPart* p = s.part(g->second)) add(p->name, o, false);
            continue;
        }
        const std::vector<std::string> carried = dn::partsOfObject(o);
        if (!carried.empty()) {
            for (const std::string& c : carried) {
                if (const dn::StructPart* p = s.part(c)) add(p->name, o, false);
                else m.stray.push_back("#" + std::to_string(o.id) + " is part '" + c + "', which the structure does not have");
            }
            continue;
        }
        const std::string byName = dn::partForName(s, o.name);
        if (byName.empty()) {
            m.unparted.push_back(o.id);
            continue;
        }
        (ON_Curve::Cast(o.geometry.get()) ? namedCurves : named)[byName].push_back(&o);
    }
    for (const auto& [part, objs] : named)
        for (const dn::Object* o : objs) add(part, *o, true);
    for (const auto& [part, objs] : namedCurves)
        for (const dn::Object* o : objs) {
            if (named.count(part) || m.ids.count(part)) m.unparted.push_back(o->id);
            else add(part, *o, true);
        }
    std::sort(m.unparted.begin(), m.unparted.end());
    ON_BoundingBox all;
    for (const auto& [part, boxes] : m.boxes)
        for (const dn::PartBox& b : boxes) all.Union(ON_BoundingBox(ON_3dPoint(b.min), ON_3dPoint(b.max)));
    m.diag = all.IsValid() ? all.Diagonal().Length() : 0;
    return m;
}

double tolOf(const dn::Document& doc, const Mapping& m) { return std::max(10 * doc.absoluteTolerance(), 0.002 * m.diag); }

std::map<long long, std::string> givenMap(const QJsonObject& req)
{
    std::map<long long, std::string> out;
    const QJsonObject map = req.value(QStringLiteral("map")).toObject();
    for (auto it = map.begin(); it != map.end(); ++it)
        for (const auto& v : it.value().toArray()) out[v.toInteger()] = it.key().toStdString();
    return out;
}

QJsonObject checkJson(const dn::StructureCheck& c)
{
    return {{"summary", QString::fromStdString(c.summary())}, {"fails", lines(c.fails)}, {"holds", lines(c.holds)}, {"counts", lines(c.counts)},
            {"relations", c.relations}, {"failing", c.failing}, {"counts_off", c.countsOff}, {"tol", c.tol}};
}

QJsonObject mappingJson(const dn::PartStructure& s, const Mapping& m)
{
    QJsonObject parts;
    for (const dn::StructPart& p : s.parts) {
        QJsonArray ids;
        for (long long id : m.ids.count(p.name) ? m.ids.at(p.name) : std::vector<long long>{}) ids.append(id);
        double diag = 0;
        if (m.boxes.count(p.name)) {
            ON_BoundingBox u;
            for (const dn::PartBox& b : m.boxes.at(p.name)) u.Union(ON_BoundingBox(ON_3dPoint(b.min), ON_3dPoint(b.max)));
            diag = u.IsValid() ? u.Diagonal().Length() : 0;
        }
        parts[QString::fromStdString(p.name)] = QJsonObject{{"ids", ids}, {"count", p.count}, {"inferred", p.inferred}, {"basis", QString::fromStdString(p.basis)},
                                                            {"ask", p.ask}, {"size", diag}};
    }
    QJsonArray objects, unparted;
    for (const auto& [id, part] : m.partOf) objects.append(QJsonObject{{"id", id}, {"part", QString::fromStdString(part)}, {"by_name", m.byName.count(id) > 0}});
    for (long long id : m.unparted) unparted.append(id);
    return {{"parts", parts}, {"objects", objects}, {"unparted", unparted}, {"stray", lines(m.stray)}};
}

std::mutex g_printLock;
std::map<const dn::Document*, std::string> g_lastPrint;  // what the structure's objects were when last said

std::string printOf(const dn::Document& doc, const Mapping& m, const std::string& structureText)
{
    std::string p = structureText;
    for (const auto& [id, part] : m.partOf) {
        const dn::Object* o = doc.find(dn::ObjectId(id));
        p += "|" + std::to_string(id) + ":" + part + ":" + std::to_string(reinterpret_cast<quintptr>(o ? o->geometry.get() : nullptr));
    }
    return p;
}

}  // namespace

QJsonObject mcpStructureRequest(dn::Document& doc, const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("get"));
    const auto kept = stored(doc);
    if (op == u"changed") {
        if (!kept) return {{"ok", true}};
        const Mapping m = mapObjects(doc, *kept, {});
        const std::string print = printOf(doc, m, dn::documentTextValue(doc, dn::kStructureKey));
        {
            const std::lock_guard<std::mutex> hold(g_printLock);
            std::string& last = g_lastPrint[&doc];
            if (last == print) return {{"ok", true}};
            last = print;
        }
        const dn::StructureCheck c = dn::checkPartStructure(*kept, m.boxes, tolOf(doc, m));
        return {{"ok", true}, {"check", checkJson(c)}};
    }
    if (op == u"get" || op == u"check") {
        std::optional<dn::PartStructure> s = kept;
        if (req.contains(QStringLiteral("structure"))) {
            std::string why;
            s = dn::readPartStructure(toCore(req.value(QStringLiteral("structure"))), &why);
            if (!s) return fail(QStringLiteral("structure: %1.").arg(QString::fromStdString(why)));
        }
        if (!s) return {{"ok", true}, {"none", true}};
        const Mapping m = mapObjects(doc, *s, givenMap(req));
        const dn::StructureCheck c = dn::checkPartStructure(*s, m.boxes, tolOf(doc, m));
        return {{"ok", true},
                {"structure", fromCore(dn::partStructureJson(*s))},
                {"lines", lines(dn::partStructureLines(*s))},
                {"mapping", mappingJson(*s, m)},
                {"check", checkJson(c)}};
    }
    if (op != u"set") return fail(QStringLiteral("logic structure: op is get, set, check or changed."));
    std::string why;
    const auto s = dn::readPartStructure(toCore(req.value(QStringLiteral("structure"))), &why);
    if (!s) return fail(QStringLiteral("structure: %1.").arg(QString::fromStdString(why)));
    const std::map<long long, std::string> given = givenMap(req);
    const bool keep = req.value(QStringLiteral("keep")).toBool();
    QJsonArray changes;
    if (kept) changes = lines(dn::partStructureChanges(*kept, *s));
    else changes.append(QStringLiteral("(no structure was kept before)"));
    int tagged = 0;
    if (keep) {
        dn::setDocumentText(doc, dn::kStructureKey, dn::json::write(dn::partStructureJson(*s)));
        syncStoryboard(doc, *s);  // card 39X2: the storyboard shows the strategy the plan gave
        if (req.value(QStringLiteral("tag")).toBool()) {
            // Each object matched by the plan's own list or by its name carries its part from now on (one undo step).
            const Mapping m = mapObjects(doc, *s, given);
            std::vector<std::pair<dn::ObjectId, std::vector<std::string>>> to;
            for (const auto& [id, part] : m.partOf) {
                const dn::Object* o = doc.find(dn::ObjectId(id));
                if (!o) continue;
                std::vector<std::string> parts;
                for (const auto& [pid, ids] : m.ids)
                    if (std::find(ids.begin(), ids.end(), id) != ids.end()) parts.push_back(pid);
                if (dn::partsOfObject(*o) != parts) to.emplace_back(o->id, parts);
            }
            if (!to.empty()) {
                doc.beginUndo("[AI] structure");
                for (const auto& [id, parts] : to)
                    if (const dn::Object* o = doc.find(id)) tagged += doc.setObjectUserStrings(id, dn::withObjectParts(o->userStrings, parts)) ? 1 : 0;
                doc.endUndo();
            }
        }
    }
    const Mapping m = mapObjects(doc, *s, given);
    const dn::StructureCheck c = dn::checkPartStructure(*s, m.boxes, tolOf(doc, m));
    if (keep) {
        const std::lock_guard<std::mutex> hold(g_printLock);
        g_lastPrint[&doc] = printOf(doc, m, dn::documentTextValue(doc, dn::kStructureKey));
    }
    return {{"ok", true},
            {"kept", keep},
            {"had", kept.has_value()},
            {"changes", changes},
            {"tagged", tagged},
            {"lines", lines(dn::partStructureLines(*s))},
            {"mapping", mappingJson(*s, m)},
            {"check", checkJson(c)}};
}

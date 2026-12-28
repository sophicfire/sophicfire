// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): run_code's engine. A fresh QJSEngine for each run, with no extension
// installed: the script has the language and the global `dn` (code/CodeApi.cpp's prelude, written in JavaScript over
// the native functions below), nothing else. The native functions do the work on the host's model: command lines and
// the inputs a waiting command asks for, geometry from numbers, transforms, names, layers and groups, reading objects
// and their faces and edges, DNURBS's MCP tools (in the window). Each one says what it made, changed and removed.
#include "code/CodeEngine.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QJSValue>
#include <QJSValueIterator>
#include <QJsonDocument>
#include <QObject>
#include <QRegularExpression>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#if defined(__APPLE__)
#include <mach/mach.h>
#elif defined(__linux__)
#include <cstdio>
#include <unistd.h>
#elif defined(_WIN32)
#include "core/WinPosix.h"
#endif

#include "code/CodeApi.h"
#include "code/CodeCreative.h"  // card 39E: p5-style creative coding
#include "code/CodeHost.h"
#include "code/CodeThree.h"
#include "code/CodeTranspile.h"  // card THREE-JS: three.js in scripts
#include "code/CodeThreeNurbs.h"  // card THREE-JS2: three.js as NURBS
#include "core/BrepWhere.h"
#include "core/ClippingSection.h"  // card CODEGEN2: dn.section
#include "core/CommandRunner.h"
#include "core/CurveMath.h"         // card 38A: lengths and closest points
#include "core/MeshCleanup.h"       // card 39Z: what is wrong with a mesh
#include "core/PointsFromObjects.h"
#include "core/SurfaceTools.h"
#include "core/Document.h"
#include "core/GeometryEval.h"  // card 39D: shared with the Python script node
#include "core/LayerNames.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"
#include "core/SubDRegions.h"
#include "core/ThroughPoints.h"
#include "core/ToolsFiles.h"
#include "core/TraceryDoc.h"  // card 47A: construction step graphs
#include "core/TraceryDesign.h"  // card 47C: tracery motifs, trimmed bars
#include "core/TraceryAi.h"      // card 47F: the four-stage spec and the relations
#include "core/TraceryPlate.h"   // card 47F: the construction plate
#include "core/History.h"
#include "core/TraceryDrag.h"  // card 47B: dragging them
#include "core/TraceryPattern.h"  // card 47D: pattern fields, cut and map
#include "core/TracerySolid.h"  // card 47E: solids, checks, cut lines
#include "core/Proportion.h"  // card 48B: dn.proportions
#include "core/GrammarDoc.h"  // card 48C: dn.grammar
#include "core/TraceryArches.h"     // card 48A: arches and the volute
#include "core/TraceryMouldings.h"  // card 48A: moulding sections
#include "core/nodes/Json.h"
#include "core/commands/TransformCommand.h"
#include "core/nodes/Json.h"

namespace dn::code {

namespace {

// ---- memory ------------------------------------------------------------------------------------------------------
double residentMb()
{
#if defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, task_info_t(&info), &count) != KERN_SUCCESS) return 0;
    return double(info.resident_size) / (1024.0 * 1024.0);
#elif defined(__linux__)
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    return double(resident) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
#elif defined(_WIN32)
    return dn::winposix::residentBytes() / (1024.0 * 1024.0);
#else
    return 0;
#endif
}

// ---- what changed --------------------------------------------------------------------------------------------------
struct Stamp {
    const void* geometry = nullptr;
    int layer = 0;
    std::string name;
    bool hidden = false, locked = false;
    unsigned colour = 0;
    size_t groups = 0, tags = 0;
    bool operator==(const Stamp&) const = default;
};
using Snapshot = std::map<ObjectId, Stamp>;

Snapshot snapshotOf(const Document& doc)
{
    Snapshot s;
    for (const Object& o : doc.objects())
        s[o.id] = Stamp{o.geometry.get(), o.layer, o.name, o.hidden, o.locked, o.color.WindowsRGB(), o.groups.size(), o.tags.size()};
    return s;
}

struct Diff {
    std::vector<ObjectId> made, changed, removed;
};
Diff diffOf(const Snapshot& before, const Snapshot& after)
{
    Diff d;
    for (const auto& [id, st] : after) {
        auto it = before.find(id);
        if (it == before.end()) d.made.push_back(id);
        else if (!(it->second == st)) d.changed.push_back(id);
    }
    for (const auto& [id, st] : before)
        if (!after.count(id)) d.removed.push_back(id);
    return d;
}

// Control points and vertices an object carries (the size guard's measure).
long long pointsOf(const ON_Geometry* g)
{
    if (!g) return 0;
    if (auto* c = ON_NurbsCurve::Cast(g)) return c->CVCount();
    if (auto* s = ON_NurbsSurface::Cast(g)) return (long long)s->CVCount(0) * s->CVCount(1);
    if (auto* m = ON_Mesh::Cast(g)) return m->VertexCount();
    if (auto* sd = ON_SubD::Cast(g)) return sd->VertexCount();
    if (auto* b = ON_Brep::Cast(g)) {
        long long n = 0;
        for (int i = 0; i < b->m_S.Count(); ++i) {
            const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(b->m_S[i]);
            n += ns ? (long long)ns->CVCount(0) * ns->CVCount(1) : 16;
        }
        return n;
    }
    if (auto* e = ON_Extrusion::Cast(g)) {
        const ON_NurbsCurve* p = e->m_profile ? ON_NurbsCurve::Cast(e->m_profile) : nullptr;
        return 2 * (p ? p->CVCount() : 8);
    }
    return 1;
}

QJsonObject toQt(const std::string& json)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
}

// One object as a row of the answer: id, kind, name, layer, box, closed, valid and its measures.
// Card 77H (batch58 58J): a kind name a script can test without knowing openNURBS's classes (Brep, LineCurve,
// NurbsCurve ...): point, points, curve, surface (one face), polysurface (several faces; closed says whether a solid),
// mesh, subd, annotation (texts, dimensions, hatches), sdf, cage, block, other.
QString familyOf(const ON_Geometry& g)
{
    const std::string k = objectKindName(g);
    if (k == "SDF") return QStringLiteral("sdf");
    if (k == "Cage") return QStringLiteral("cage");
    if (ON_Point::Cast(&g)) return QStringLiteral("point");
    if (ON_PointCloud::Cast(&g)) return QStringLiteral("points");
    if (ON_Curve::Cast(&g)) return QStringLiteral("curve");
    if (ON_Mesh::Cast(&g)) return QStringLiteral("mesh");
    if (ON_SubD::Cast(&g)) return QStringLiteral("subd");
    if (const auto* b = ON_Brep::Cast(&g)) return b->m_F.Count() == 1 ? QStringLiteral("surface") : QStringLiteral("polysurface");
    if (const auto* e = ON_Extrusion::Cast(&g)) return e->IsCapped() ? QStringLiteral("polysurface") : QStringLiteral("surface");
    if (ON_Surface::Cast(&g)) return QStringLiteral("surface");
    if (ON_InstanceRef::Cast(&g)) return QStringLiteral("block");
    if (ON_Annotation::Cast(&g) || ON_Hatch::Cast(&g) || ON_TextDot::Cast(&g)) return QStringLiteral("annotation");
    return QStringLiteral("other");
}

QJsonObject rowOf(const Document& doc, const Object& o)
{
    const QJsonObject d = toQt(objectDetails(doc, o, false).json());  // only what the row keeps
    QJsonObject r;
    static const char* const keep[] = {"id",     "kind",  "name",   "layer",  "closed", "valid",    "volume",         "area",
                                       "length", "faces", "edges",  "vertices", "degree", "control_points", "radius", "centre"};
    for (const char* k : keep)
        if (d.contains(QLatin1String(k))) r[QLatin1String(k)] = d.value(QLatin1String(k));
    const QJsonObject box = d.value(QStringLiteral("box")).toObject().isEmpty() ? toQt(boxInfo(objectBox(doc, o)).json())
                                                                                : d.value(QStringLiteral("box")).toObject();
    for (const char* k : {"min", "max", "size"})
        if (box.contains(QLatin1String(k))) r[QLatin1String(k)] = box.value(QLatin1String(k));
    r[QStringLiteral("id")] = qint64(o.id);
    if (o.geometry) r[QStringLiteral("family")] = familyOf(*o.geometry);  // card 77H
    if (!o.name.empty()) r[QStringLiteral("name")] = QString::fromStdString(o.name);
    if (!o.tags.empty()) {
        QJsonArray t;
        for (const auto& s : o.tags) t.append(QString::fromStdString(s));
        r[QStringLiteral("tags")] = t;
    }
    return r;
}

QJsonValue jsonOfJs(const QJSValue& v)
{
    if (v.isUndefined()) return QJsonValue(QJsonValue::Undefined);
    return QJsonValue::fromVariant(v.toVariant());
}

QString compact(const QJsonValue& v)
{
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}

bool pointOf(const QJsonValue& v, ON_3dPoint& p)
{
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() < 2 || a.size() > 3 || !a[0].isDouble() || !a[1].isDouble() || (a.size() == 3 && !a[2].isDouble())) return false;
        p = ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() == 3 ? a[2].toDouble() : 0);
        return p.IsValid();
    }
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        if (!o.value(QStringLiteral("x")).isDouble() || !o.value(QStringLiteral("y")).isDouble()) return false;
        p = ON_3dPoint(o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble(), o.value(QStringLiteral("z")).toDouble());
        return p.IsValid();
    }
    return false;
}

std::vector<ObjectId> idsOf(const QJsonValue& v)
{
    std::vector<ObjectId> out;
    auto one = [&](const QJsonValue& x) {
        if (x.isDouble()) out.push_back(ObjectId(x.toDouble()));
        else if (x.isObject() && x.toObject().value(QStringLiteral("id")).isDouble()) out.push_back(ObjectId(x.toObject().value(QStringLiteral("id")).toDouble()));
    };
    if (v.isArray())
        for (const auto& x : v.toArray()) one(x);
    else one(v);
    return out;
}

}  // namespace

// ---- the native side of `dn` -----------------------------------------------------------------------------------------
class CodeApi : public QObject {
    Q_OBJECT
public:
    CodeApi(Host& host, QJSEngine& engine, const RunOptions& opt, const Snapshot& start)
        : m_host(host), m_engine(engine), m_opt(opt), m_start(start)
    {
        m_clock.start();
    }

    QStringList printed;
    int calls = 0;
    QStringList notes;
    std::atomic<bool> stopped{false};
    QString stopWhy;
    bool sizeStop = false;

    // A command line as typed: what it made, changed and removed.
    Q_INVOKABLE QJSValue run(const QString& line) { return drive(QJsonArray{QJsonObject{{"line", line}}}); }

    // A command started and given its inputs step by step (see CodeApi.h's drive steps).
    Q_INVOKABLE QJSValue drive(const QJSValue& stepsJs) { return drive(jsonOfJs(stepsJs).toArray()); }

    QJSValue drive(const QJsonArray& steps)
    {
        if (!enter()) return {};
        Document& doc = m_host.doc();
        CommandRunner& run = m_host.runner();
        const Snapshot before = snapshotOf(doc);
        const unsigned runsBefore = run.runCount();
        QString command;
        for (int i = 0; i < steps.size(); ++i) {
            const QJsonObject st = steps[i].toObject();
            QString why;
            if (st.contains(QStringLiteral("line"))) {
                const QString line = st.value(QStringLiteral("line")).toString().trimmed();
                if (line.isEmpty()) continue;
                const std::vector<std::string> words = macroWords(line.toStdString());
                const std::string name = words.empty() ? std::string() : words.front();
                if (const std::string r = refusedCommand(name, m_host.fileCommand(name)); !r.empty()) return fail(QString::fromStdString(r));
                if (command.isEmpty()) command = QString::fromStdString(name);
                const Outcome o = m_host.playLine(line.toStdString());
                m_host.settle();
                if (!o.ok) return failAfter(QStringLiteral("%1: %2").arg(line, QString::fromStdString(o.error)));
                if (!o.note.empty()) notes << QString::fromStdString(o.note);
                continue;
            }
            if (st.contains(QStringLiteral("select"))) {
                if (const QString w = selectOnly(idsOf(st.value(QStringLiteral("select")))); !w.isEmpty()) return failAfter(w);
                m_host.settle();
                continue;
            }
            if (st.contains(QStringLiteral("parts"))) {
                const QJsonObject p = st.value(QStringLiteral("parts")).toObject();
                const ObjectId id = ObjectId(p.value(QStringLiteral("id")).toDouble());
                const QString kind = p.value(QStringLiteral("kind")).toString(QStringLiteral("edge"));
                const QString mode = p.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
                std::vector<int> idx;
                for (const auto& v : p.value(QStringLiteral("indices")).toArray()) idx.push_back(v.toInt(-1));
                const Object* o = doc.find(id);
                if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id)));
                if (hasMeshSubDParts(*o->geometry)) {
                    const PartKind k = kind.startsWith(u'f') ? PartKind::Face : kind.startsWith(u'v') ? PartKind::Vertex : PartKind::Edge;
                    const PartsPicked got = selectMeshSubDParts(doc, run.active() ? &run.prompt() : nullptr, id, idx, k, mode.toStdString());
                    if (!got.why.empty()) return failAfter(QString::fromStdString(got.why));
                    if (got.input) run.input(*got.input);
                } else {
                    const std::string w = selectParts(doc, id, idx, kind.startsWith(u'f'), mode.toStdString());
                    if (!w.empty()) return failAfter(QString::fromStdString(w));
                }
                m_host.settle();
                continue;
            }
            if (!run.active()) {
                if (st.contains(QStringLiteral("enter"))) continue;  // nothing left to finish
                return fail(QStringLiteral("step %1 (%2): no command is waiting for it%3")
                                .arg(i + 1)
                                .arg(compact(st), command.isEmpty() ? QString() : QStringLiteral(" (%1 had already ended)").arg(command)));
            }
            if (st.contains(QStringLiteral("object"))) {
                const ObjectGiven g = objectInput(doc, run.prompt(), ObjectId(st.value(QStringLiteral("object")).toDouble()),
                                                  st.value(QStringLiteral("end")).toString().toStdString());
                if (!g.why.empty()) return failAfter(QString::fromStdString(g.why));
                if (g.select) doc.select(ObjectId(st.value(QStringLiteral("object")).toDouble()), true);
                else run.input(*g.input);
            } else if (st.contains(QStringLiteral("edge")) || st.contains(QStringLiteral("face"))) {
                const bool face = st.contains(QStringLiteral("face"));
                const QJsonArray a = st.value(face ? QStringLiteral("face") : QStringLiteral("edge")).toArray();
                const ObjectId id = ObjectId(a.at(0).toDouble());
                const int index = a.at(1).toInt(-1);
                const Object* o = doc.find(id);
                if (o && hasMeshSubDParts(*o->geometry)) {
                    const PartGiven g = meshSubDPartInput(doc, run.prompt(), id, face ? PartKind::Face : PartKind::Edge, index);
                    if (!g.why.empty()) return failAfter(QString::fromStdString(g.why));
                    if (g.pick) doc.selectSubDPart(*g.pick, true);
                    else run.input(*g.input);
                } else {
                    std::string w;
                    auto in = partInput(doc, run.prompt(), id, face ? index : -1, face ? -1 : index, w);
                    if (!in) return failAfter(QString::fromStdString(w));
                    run.input(*in);
                }
            } else if (st.contains(QStringLiteral("point"))) {
                ON_3dPoint p;
                if (!pointOf(st.value(QStringLiteral("point")), p)) return fail(QStringLiteral("step %1: point is [x, y, z]").arg(i + 1));
                run.input(Input::picked(p));
            } else if (st.contains(QStringLiteral("text"))) {
                run.typed(st.value(QStringLiteral("text")).toString().toStdString());
            } else if (st.contains(QStringLiteral("enter"))) {
                run.input(Input::enter());
            } else {
                return fail(QStringLiteral("step %1: %2 is not a step (line, select, parts, object, edge, face, point, text, enter)").arg(i + 1).arg(compact(st)));
            }
            m_host.settle();
        }
        if (run.active()) {
            const QString waiting = QString::fromStdString(run.runningName()), prompt = QString::fromStdString(run.promptLine());
            const QString said = lastSaid(run, 2);
            run.input(Input::escape());
            m_host.settle();
            return failAfter(QStringLiteral("%1 was still waiting (%2) when its inputs ran out%3: give it the rest, or see how it is used "
                                            "(describe_script_api, describe_command %1). It was cancelled.")
                                 .arg(waiting, prompt, said.isEmpty() ? QString() : QStringLiteral("; it said: ") + said));
        }
        if (run.runCount() != runsBefore && run.lastEnded().cancelled) {
            const QString msg = QString::fromStdString(run.lastEnded().message);
            return failAfter(QStringLiteral("%1 was cancelled%2").arg(QString::fromStdString(run.lastEnded().name), msg.isEmpty() ? QString() : QStringLiteral(": ") + msg));
        }
        return result(before);
    }

    // Objects selected (nothing else selected).
    Q_INVOKABLE QJSValue select(const QJSValue& ids)
    {
        if (!enter()) return {};
        const std::vector<ObjectId> list = idsOf(jsonOfJs(ids));
        if (const QString w = selectOnly(list); !w.isEmpty()) return fail(w);
        return js(int(list.size()));
    }

    // Geometry made from numbers (see CodeApi.h's make specs).
    Q_INVOKABLE QJSValue make(const QJSValue& specJs)
    {
        if (!enter()) return {};
        const QJsonObject s = jsonOfJs(specJs).toObject();
        const QString type = s.value(QStringLiteral("type")).toString();
        std::vector<std::unique_ptr<ON_Geometry>> made;
        QString why;
        auto points = [&](const QString& key, std::vector<ON_3dPoint>& out) {
            for (const auto& v : s.value(key).toArray()) {
                ON_3dPoint p;
                if (!pointOf(v, p)) return false;
                out.push_back(p);
            }
            return true;
        };
        auto point = [&](const QString& key, ON_3dPoint& p) { return pointOf(s.value(key), p); };
        auto plane = [&](const ON_3dPoint& origin) {
            ON_3dPoint n(0, 0, 1), x;
            if (s.contains(QStringLiteral("normal"))) pointOf(s.value(QStringLiteral("normal")), n);
            ON_3dVector nv(n);
            if (nv.IsTiny()) nv = ON_3dVector::ZAxis;
            if (s.contains(QStringLiteral("xaxis")) && pointOf(s.value(QStringLiteral("xaxis")), x)) {
                ON_3dVector xv(x);
                ON_3dVector yv = ON_CrossProduct(nv, xv);
                if (!yv.IsTiny()) return ON_Plane(origin, xv, yv);
            }
            if (nv.IsParallelTo(ON_3dVector::ZAxis) == 1) return ON_Plane(origin, ON_3dVector::XAxis, ON_3dVector::YAxis);
            return ON_Plane(origin, nv);
        };
        if (type == u"points") {
            std::vector<ON_3dPoint> pts;
            if (!points(QStringLiteral("points"), pts) || pts.empty()) return fail(QStringLiteral("points: a list of [x, y, z]"));
            for (const auto& p : pts) made.push_back(std::make_unique<ON_Point>(p));
        } else if (type == u"line") {
            ON_3dPoint a, b;
            if (!point(QStringLiteral("from"), a) || !point(QStringLiteral("to"), b)) return fail(QStringLiteral("line: two points [x, y, z]"));
            if (a.DistanceTo(b) <= 0) return fail(QStringLiteral("line: its two ends are at the same place"));
            made.push_back(std::make_unique<ON_LineCurve>(a, b));
        } else if (type == u"polyline") {
            std::vector<ON_3dPoint> pts;
            if (!points(QStringLiteral("points"), pts) || pts.size() < 2) return fail(QStringLiteral("polyline: at least two points [x, y, z]"));
            ON_Polyline pl;
            for (const auto& p : pts) pl.Append(p);
            if (s.value(QStringLiteral("closed")).toBool() && pts.front().DistanceTo(pts.back()) > 0) pl.Append(pts.front());
            auto c = std::make_unique<ON_PolylineCurve>(pl);
            made.push_back(std::move(c));
        } else if (type == u"circle" || type == u"arc") {
            ON_3dPoint c;
            const double r = s.value(QStringLiteral("radius")).toDouble();
            if (!point(QStringLiteral("center"), c) || !(r > 0)) return fail(QStringLiteral("%1: center [x, y, z] and radius > 0").arg(type));
            const ON_Plane pl = plane(c);
            if (type == u"circle") {
                made.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(pl, r)));
            } else {
                const double a0 = s.value(QStringLiteral("start")).toDouble() * ON_PI / 180, a1 = s.value(QStringLiteral("end")).toDouble() * ON_PI / 180;
                if (!(a1 > a0) || a1 - a0 > 2 * ON_PI + 1e-12) return fail(QStringLiteral("arc: end angle above start, at most 360 degrees round"));
                made.push_back(std::make_unique<ON_ArcCurve>(ON_Arc(ON_Circle(pl, r), ON_Interval(a0, a1))));
            }
        } else if (type == u"arc3") {
            ON_3dPoint a, b, c;
            if (!point(QStringLiteral("start"), a) || !point(QStringLiteral("through"), b) || !point(QStringLiteral("end"), c))
                return fail(QStringLiteral("arc3: start, through and end points"));
            ON_Arc arc;
            if (!arc.Create(a, b, c)) return fail(QStringLiteral("arc3: the three points are in a line"));
            made.push_back(std::make_unique<ON_ArcCurve>(arc));
        } else if (type == u"interp" || type == u"nurbs") {
            std::vector<ON_3dPoint> pts;
            if (!points(QStringLiteral("points"), pts)) return fail(QStringLiteral("%1: points [[x, y, z] ...]").arg(type));
            const bool closed = s.value(QStringLiteral("closed")).toBool();
            const int degree = s.value(QStringLiteral("degree")).toInt(3);
            if (type == u"interp") {
                auto c = curveFromPoints(pts, degree == 1 ? 1 : 3, true, closed);
                if (!c) return fail(QStringLiteral("interp: too few points (2, or 3 closed), or two in a row at the same place"));
                made.push_back(std::move(c));
            } else {
                const QJsonArray w = s.value(QStringLiteral("weights")).toArray(), k = s.value(QStringLiteral("knots")).toArray();
                if (degree < 1 || degree > 11) return fail(QStringLiteral("nurbs: degree 1 to 11"));
                if (int(pts.size()) < degree + 1) return fail(QStringLiteral("nurbs: degree %1 needs at least %2 control points").arg(degree).arg(degree + 1));
                if (!w.isEmpty() && w.size() != int(pts.size())) return fail(QStringLiteral("nurbs: one weight per control point"));
                if (closed && (!w.isEmpty() || !k.isEmpty())) return fail(QStringLiteral("nurbs: closed takes no weights or knots (a periodic uniform curve)"));
                auto c = std::make_unique<ON_NurbsCurve>();
                if (closed) {
                    ON_3dPointArray arr;
                    for (const auto& p : pts) arr.Append(p);
                    if (!c->CreatePeriodicUniformNurbs(3, degree + 1, arr.Count(), arr)) return fail(QStringLiteral("nurbs: could not make a closed curve of these points"));
                } else {
                    const bool rational = !w.isEmpty();
                    c->Create(3, rational, degree + 1, int(pts.size()));
                    for (int i = 0; i < int(pts.size()); ++i) {
                        if (rational) {
                            const double wi = w[i].toDouble();
                            if (!(wi > 0)) return fail(QStringLiteral("nurbs: weights above 0"));
                            c->SetCV(i, ON_4dPoint(pts[size_t(i)].x * wi, pts[size_t(i)].y * wi, pts[size_t(i)].z * wi, wi));
                        } else {
                            c->SetCV(i, pts[size_t(i)]);
                        }
                    }
                    if (k.isEmpty()) {
                        c->MakeClampedUniformKnotVector(1.0);
                    } else {
                        if (k.size() != c->KnotCount())
                            return fail(QStringLiteral("nurbs: %1 knots for degree %2 and %3 points (count = points + degree - 1)").arg(c->KnotCount()).arg(degree).arg(pts.size()));
                        for (int i = 0; i < k.size(); ++i) c->m_knot[i] = k[i].toDouble();
                    }
                }
                made.push_back(std::move(c));
            }
        } else if (type == u"surface") {
            const QJsonArray rows = s.value(QStringLiteral("points")).toArray();
            const int nu = int(rows.size()), nv = nu ? int(rows[0].toArray().size()) : 0;
            const int du = s.value(QStringLiteral("degree_u")).toInt(3), dv = s.value(QStringLiteral("degree_v")).toInt(3);
            if (nu < 2 || nv < 2) return fail(QStringLiteral("surface: a grid of points, at least 2 x 2 ([[p00, p01 ...], [p10 ...] ...])"));
            const int ou = std::min(std::max(du, 1), nu - 1) + 1, ov = std::min(std::max(dv, 1), nv - 1) + 1;
            const QJsonArray wrows = s.value(QStringLiteral("weights")).toArray();
            auto srf = std::make_unique<ON_NurbsSurface>(3, !wrows.isEmpty(), ou, ov, nu, nv);
            for (int i = 0; i < nu; ++i) {
                const QJsonArray row = rows[i].toArray();
                if (int(row.size()) != nv) return fail(QStringLiteral("surface: every row of the grid has %1 points (row %2 has %3)").arg(nv).arg(i).arg(row.size()));
                for (int j = 0; j < nv; ++j) {
                    ON_3dPoint p;
                    if (!pointOf(row[j], p)) return fail(QStringLiteral("surface: point [%1][%2] is not [x, y, z]").arg(i).arg(j));
                    if (!wrows.isEmpty()) {
                        const double w = wrows.at(i).toArray().at(j).toDouble(1);
                        srf->SetCV(i, j, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
                    } else {
                        srf->SetCV(i, j, p);
                    }
                }
            }
            srf->MakeClampedUniformKnotVector(0, 1.0);
            srf->MakeClampedUniformKnotVector(1, 1.0);
            if (ou - 1 != du || ov - 1 != dv) notes << QStringLiteral("surface: degree lowered to %1 x %2 (fewer points than the degree needs)").arg(ou - 1).arg(ov - 1);
            // As the surface commands make it: a polysurface of one face (what OffsetSrf, Shell ... take).
            std::unique_ptr<ON_Brep> b(ON_Brep::New());
            ON_Surface* face = srf.release();
            if (!b->Create(face)) {
                delete face;
                return fail(QStringLiteral("surface: these points do not make a valid surface"));
            }
            made.push_back(std::move(b));
        } else if (type == u"mesh") {
            std::vector<ON_3dPoint> vs;
            if (!points(QStringLiteral("vertices"), vs) || vs.size() < 3) return fail(QStringLiteral("mesh: vertices [[x, y, z] ...] (at least 3)"));
            const QJsonArray faces = s.value(QStringLiteral("faces")).toArray();
            auto m = std::make_unique<ON_Mesh>(int(faces.size()), int(vs.size()), false, false);
            for (const auto& p : vs) m->m_V.Append(ON_3fPoint(p));
            for (int i = 0; i < faces.size(); ++i) {
                const QJsonArray f = faces[i].toArray();
                if (f.size() != 3 && f.size() != 4) return fail(QStringLiteral("mesh: face %1 has 3 or 4 vertex indices").arg(i));
                int v[4];
                for (int j = 0; j < int(f.size()); ++j) {
                    v[j] = f[j].toInt(-1);
                    if (v[j] < 0 || v[j] >= int(vs.size())) return fail(QStringLiteral("mesh: face %1 names vertex %2 (there are %3)").arg(i).arg(v[j]).arg(vs.size()));
                }
                if (f.size() == 3) m->SetTriangle(m->m_F.Count(), v[0], v[1], v[2]);
                else m->SetQuad(m->m_F.Count(), v[0], v[1], v[2], v[3]);
            }
            m->ComputeVertexNormals();
            m->BoundingBox();
            // Card 39Z: say what is wrong with the numbers, counted and where (the chair test's mesh was refused with
            // only "not valid"): faces with no area or a corner twice are dropped (they leave vertices with no normal,
            // which ON_Mesh counts as not valid), and turned-over faces, non-manifold edges and pieces are told.
            const MeshProblems found = meshProblems(*m);
            if (!m->IsValid()) {
                const CullResult cut = cullDegenerateMeshFaces(*m, 0.0);
                m->CullUnusedVertices();
                m->m_N.Destroy();
                m->ComputeVertexNormals();
                m->BoundingBox();
                if (m->m_F.Count() == 0 || !m->IsValid())
                    return fail(QStringLiteral("mesh: the geometry made from these numbers is not valid: %1").arg(QString::fromStdString(found.text())));
                notes << QStringLiteral("mesh: %1 faces with no area or a corner twice dropped, %2 vertices no face used dropped (%3)")
                             .arg(cut.removed)
                             .arg(cut.vertices + found.unusedVertices)
                             .arg(QString::fromStdString(found.text()));
            } else if (found.nonManifoldEdges || found.flippedEdges || found.pieces > 1 || found.degenerateFaces) {
                notes << QStringLiteral("mesh: made, but %1").arg(QString::fromStdString(found.text()));
            }
            made.push_back(std::move(m));
        } else {
            return fail(QStringLiteral("make: no type %1").arg(type));
        }
        Document& doc = m_host.doc();
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: " + type.toStdString());
        for (auto& g : made) {
            ON_TextLog log;
            if (!g->IsValid(&log)) {
                doc.cancelUndo();
                return fail(QStringLiteral("%1: the geometry made from these numbers is not valid").arg(type));
            }
            doc.add(*g);
        }
        doc.endUndo();
        return result(before);
    }

    // Objects moved, turned, scaled ... by a 4 x 4 matrix (rows), or copies of them so.
    Q_INVOKABLE QJSValue xform(const QJSValue& idsJs, const QJSValue& matrixJs, bool copy)
    {
        if (!enter()) return {};
        const std::vector<ObjectId> ids = idsOf(jsonOfJs(idsJs));
        const QJsonArray m = jsonOfJs(matrixJs).toArray();
        if (m.size() != 16) return fail(QStringLiteral("transform: a 4 x 4 matrix of 16 numbers"));
        ON_Xform xf;
        for (int i = 0; i < 16; ++i) xf.m_xform[i / 4][i % 4] = m[i].toDouble();
        if (!xf.IsValid() || xf.Determinant() == 0) return fail(QStringLiteral("transform: the matrix flattens the objects (determinant 0)"));
        Document& doc = m_host.doc();
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id)));
            if (o->locked) return fail(QStringLiteral("object %1 is locked").arg(qint64(id)));
            if (const std::string ro = copy ? std::string() : m_host.readOnlyWhy(id); !ro.empty()) return fail(QString::fromStdString(ro));  // card CODEGEN2
        }
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo(copy ? "code: copy" : "code: transform");
        // As the transform commands do it (Move, Rotate, Scale ... and their copies): the same rules for every kind.
        std::vector<ObjectId> copies;
        const std::string problem = applyTransform(doc, ids, xf, copy, copies);
        if (!problem.empty()) {
            doc.cancelUndo();
            return fail(QStringLiteral("transform: %1").arg(QString::fromStdString(problem)));
        }
        doc.endUndo();
        return result(before);
    }

    Q_INVOKABLE QJSValue remove(const QJSValue& idsJs)
    {
        if (!enter()) return {};
        const std::vector<ObjectId> ids = idsOf(jsonOfJs(idsJs));
        Document& doc = m_host.doc();
        for (ObjectId id : ids) {
            if (!doc.find(id)) return fail(QStringLiteral("no object %1 to remove").arg(qint64(id)));
            if (const std::string ro = m_host.readOnlyWhy(id); !ro.empty()) return fail(QString::fromStdString(ro));  // card CODEGEN2
        }
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: remove");
        for (ObjectId id : ids) doc.remove(id);
        doc.endUndo();
        return result(before);
    }

    // Name, layer, colour, hidden, locked, tags of objects.
    Q_INVOKABLE QJSValue set(const QJSValue& idsJs, const QJSValue& propsJs)
    {
        if (!enter()) return {};
        const std::vector<ObjectId> ids = idsOf(jsonOfJs(idsJs));
        const QJsonObject p = jsonOfJs(propsJs).toObject();
        Document& doc = m_host.doc();
        for (ObjectId id : ids) {
            if (!doc.find(id)) return fail(QStringLiteral("no object %1").arg(qint64(id)));
            if (const std::string ro = m_host.readOnlyWhy(id); !ro.empty()) return fail(QString::fromStdString(ro));  // card CODEGEN2
        }
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: properties");
        int layer = -1;
        if (p.contains(QStringLiteral("layer"))) {
            layer = layerIndex(p.value(QStringLiteral("layer")).toString(), true);
            if (layer < 0) {
                doc.cancelUndo();
                return fail(QStringLiteral("layer: give its name"));
            }
        }
        for (ObjectId id : ids) {
            if (p.contains(QStringLiteral("name"))) doc.setObjectName(id, p.value(QStringLiteral("name")).toString().toStdString());
            if (layer >= 0) doc.setObjectLayer(id, layer);
            if (p.contains(QStringLiteral("color"))) {
                const QJsonArray c = p.value(QStringLiteral("color")).toArray();
                doc.setObjectColor(id, c.size() >= 3 ? ON_Color(c[0].toInt(), c[1].toInt(), c[2].toInt()) : ON_Color::UnsetColor);
            }
            const Object* o = doc.find(id);
            if (p.contains(QStringLiteral("hidden")) || p.contains(QStringLiteral("locked")))
                doc.setState(id, p.value(QStringLiteral("hidden")).toBool(o->hidden), p.value(QStringLiteral("locked")).toBool(o->locked));
            if (p.contains(QStringLiteral("tags"))) {
                std::vector<std::string> tags;
                for (const auto& t : p.value(QStringLiteral("tags")).toArray()) tags.push_back(t.toString().toStdString());
                doc.setObjectTags(id, tags);
            }
        }
        doc.endUndo();
        return result(before);
    }

    // A layer by its name ("A::B" a sublayer), made when there is none; its index and full name.
    Q_INVOKABLE QJSValue layer(const QString& name, const QJSValue& propsJs)
    {
        if (!enter()) return {};
        const QJsonObject p = jsonOfJs(propsJs).toObject();
        Document& doc = m_host.doc();
        doc.beginUndo("code: layer");
        const int i = layerIndex(name, true);
        if (i < 0) {
            doc.cancelUndo();
            return fail(QStringLiteral("layer: give its name"));
        }
        if (p.contains(QStringLiteral("color")) || p.contains(QStringLiteral("visible")) || p.contains(QStringLiteral("locked"))) {
            Layer l = doc.layers()[size_t(i)];
            const QJsonArray c = p.value(QStringLiteral("color")).toArray();
            if (c.size() >= 3) l.color = ON_Color(c[0].toInt(), c[1].toInt(), c[2].toInt());
            l.visible = p.value(QStringLiteral("visible")).toBool(l.visible);
            l.locked = p.value(QStringLiteral("locked")).toBool(l.locked);
            doc.setLayer(i, l);
        }
        if (p.value(QStringLiteral("current")).toBool()) doc.setCurrentLayer(i);
        doc.endUndo();
        return js(QVariantMap{{"index", i}, {"name", QString::fromStdString(layerFullName(doc, i))}});
    }

    Q_INVOKABLE QJSValue group(const QJSValue& idsJs, const QString& name)
    {
        if (!enter()) return {};
        const std::vector<ObjectId> ids = idsOf(jsonOfJs(idsJs));
        Document& doc = m_host.doc();
        if (ids.size() < 2) return fail(QStringLiteral("group: two objects or more"));
        for (ObjectId id : ids)
            if (!doc.find(id)) return fail(QStringLiteral("no object %1").arg(qint64(id)));
        doc.beginUndo("code: group");
        const int gid = doc.newGroupId();
        const std::string gname = name.isEmpty() ? doc.newGroupName() : name.toStdString();
        for (ObjectId id : ids) {
            std::vector<GroupRef> g = doc.find(id)->groups;
            g.push_back(GroupRef{gid, gname});
            doc.setGroups(id, g);
        }
        doc.endUndo();
        return js(QVariantMap{{"group", gid}, {"name", QString::fromStdString(gname)}, {"ids", QJsonValue(idsJson(ids)).toVariant()}});
    }

    // Card 39E: the creative library's batches (code/CodeCreative.h): many shapes made at once, extruded or piped.
    Q_INVOKABLE QJSValue creative(const QString& op, const QJSValue& data)
    {
        if (!enter()) return {};
        const Snapshot before = snapshotOf(m_host.doc());
        QString why;
        const QJsonValue out = creativeOp(m_host.doc(), op, jsonOfJs(data), [this](const QString& n) { return layerIndex(n, true); }, notes, why);
        if (!why.isEmpty()) return fail(why);
        QJSValue r = result(before);
        if (r.isObject()) r.setProperty(QStringLiteral("out"), js(out.toArray().toVariantList()));
        return r;
    }

    // Card THREE-JS (code/CodeThree.h): three.js's module, the first time the script reads THREE (the prelude's getter;
    // the engine keeps the module, so a second read in the same engine costs nothing).
    Q_INVOKABLE QJSValue three()
    {
        if (stopped) return fail(stopWhy.isEmpty() ? QStringLiteral("the script was stopped") : stopWhy);
        if (!m_three.isUndefined()) return m_three;
        const QString path = threeModulePath();
        if (path.isEmpty())
            return fail(QStringLiteral("THREE: three.js is not installed with this Sophicfire (third_party/three/build-es2016/three.core.es2016.mjs, "
                                       "in the app's Resources/render/three)"));
        quietThreeWarnings();
        QElapsedTimer t;
        t.start();
        QJSValue m = m_engine.importModule(path);
        if (m.isError()) return fail(QStringLiteral("THREE: three.js did not load: %1").arg(m.toString()));
        m_three = m;
        threeLoadMs = double(t.nsecsElapsed()) / 1e6;
        m_engine.registerModule(QStringLiteral("three"), m);  // card THREE-JS2: the add-ons' import ... from 'three'
        return m;
    }

    // Card THREE-JS2 (code/CodeThreeLib.cpp): the NURBS side, add-ons and fonts, evaluated once per engine.
    Q_INVOKABLE QJSValue threeLib()
    {
        if (!m_threeLib.isUndefined()) return m_threeLib;
        QJSValue f = m_engine.evaluate(QString::fromUtf8(threeLibJs()), QStringLiteral("dnurbs-three"), 1);
        if (f.isError()) return fail(QStringLiteral("the three.js NURBS library did not load: %1").arg(f.toString()));
        m_threeLib = f;
        return f;
    }

    // Card THREE-JS2: an add-on of three.js (examples/jsm), one of those offered (code/CodeThree.h), once per engine.
    Q_INVOKABLE QJSValue threeAddon(const QString& name)
    {
        if (stopped) return fail(stopWhy.isEmpty() ? QStringLiteral("the script was stopped") : stopWhy);
        QString why;
        const QString path = threeAddonPath(name, why);
        if (path.isEmpty()) return fail(why);
        if (m_addons.contains(path)) return m_addons.value(path);
        if (three().isUndefined() && m_three.isUndefined()) return {};
        QElapsedTimer t;
        t.start();
        QJSValue m = m_engine.importModule(path);
        if (m.isError() || m_engine.hasError()) {
            const QJSValue e = m_engine.hasError() ? m_engine.catchError() : m;
            return fail(QStringLiteral("dn.three.addon: %1 did not load: %2").arg(name, e.toString()));
        }
        m_addons.insert(path, m);
        notes << QStringLiteral("three.js add-on %1 loaded in %2 ms").arg(QFileInfo(path).completeBaseName()).arg(double(t.nsecsElapsed()) / 1e6, 0, 'f', 0);
        return m;
    }
    Q_INVOKABLE QJSValue threeAddons() { return js(threeAddonList().toVariantList()); }

    // Card THREE-JS2: a three.js Font's data from a system font, and its glyphs one by one (code/CodeThreeFont.cpp).
    Q_INVOKABLE QJSValue threeFont(const QString& family, int weight, bool italic)
    {
        QString why;
        const QJsonObject d = threeFontData(family, weight, italic, why);
        if (d.isEmpty()) return fail(QStringLiteral("dn.three.font: ") + why);
        return js(d.toVariantMap());
    }
    Q_INVOKABLE QJSValue threeGlyph(const QString& family, int weight, bool italic, const QString& ch)
    {
        const QJsonObject g = dn::code::threeGlyph(family, weight, italic, ch);
        if (g.isEmpty()) return QJSValue(QJSValue::NullValue);
        return js(g.toVariantMap());
    }
    Q_INVOKABLE void note(const QString& text) { notes << text; }

    // Card THREE-JS2: dn.addThree's NURBS items (code/CodeThreeNurbs.h), one undo step: each made, or why not (the
    // script then makes it a mesh). With auto, what is not exact is not made either.
    Q_INVOKABLE QJSValue threeNurbs(const QJSValue& items, const QJSValue& o)
    {
        if (!enter()) return {};
        const bool yUp = o.property(QStringLiteral("yUp")).toBool(), autoMode = o.property(QStringLiteral("auto")).toBool();
        const double scale = o.property(QStringLiteral("scale")).toNumber();
        if (!(scale > 0) || !std::isfinite(scale)) return fail(QStringLiteral("dn.addThree: scale is a number above 0"));
        const QJsonArray list = jsonOfJs(items).toArray();
        Document& doc = m_host.doc();
        const double tol = doc.absoluteTolerance();
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: three.js NURBS");
        int layer = -1;
        const QString layerName = o.property(QStringLiteral("layer")).toString();
        if (!layerName.trimmed().isEmpty()) layer = layerIndex(layerName, true);
        QJsonArray answers;
        for (const auto& v : list) {
            const QJsonObject it = v.toObject();
            const ON_Xform xf = threeModelXform(it.value(QStringLiteral("m")).toArray(), yUp, scale);
            ThreeNurbsMade m = dn::code::threeNurbs(it.value(QStringLiteral("spec")).toObject(), xf, tol);
            if (!it.value(QStringLiteral("exact")).toBool(true)) m.exact = false;
            const QString given = it.value(QStringLiteral("note")).toString();
            if (!given.isEmpty()) m.notes.prepend(given);
            QJsonObject a;
            if (m.geometry.empty()) {
                a = {{"ok", false}, {"why", m.why}};
            } else if (autoMode && !m.exact && !(m.rebuilt && m.deviation >= 0 && m.deviation <= tol)) {
                // Roadmap item 10: a form made again the way it is generated counts when its own points lie within
                // the model's tolerance of the result (measured); farther off, 'auto' keeps three.js's mesh.
                a = {{"ok", false},
                     {"why", (m.rebuilt ? QStringLiteral("rebuilt as NURBS it lies farther from the three.js form than the model's tolerance %1 "
                                                         "(as: 'auto' keeps the mesh; as: 'nurbs' makes the NURBS): ").arg(tol, 0, 'g', 3)
                                        : QStringLiteral("not exact as NURBS (as: 'auto' makes it a mesh): ")) +
                                 m.notes.join(QStringLiteral("; "))}};
            } else {
                QJsonArray ids;
                const std::string name = it.value(QStringLiteral("name")).toString().toStdString();
                const QJsonArray c = it.value(QStringLiteral("color")).toArray();
                for (auto& g : m.geometry) {
                    const ObjectId id = doc.add(*g, layer);
                    if (!id) continue;
                    if (!name.empty()) doc.setObjectName(id, name);
                    if (c.size() >= 3) doc.setObjectColor(id, ON_Color(c[0].toInt(), c[1].toInt(), c[2].toInt()));
                    ids.append(qint64(id));
                }
                a = {{"ok", true}, {"ids", ids}, {"kind", m.kind}, {"exact", m.exact}, {"notes", QJsonArray::fromStringList(m.notes)}};
                if (m.rebuilt) a.insert(QStringLiteral("rebuilt"), true);
                if (m.deviation >= 0) a.insert(QStringLiteral("deviation"), m.deviation);
            }
            answers.append(a);
        }
        doc.endUndo();
        QJSValue r = result(before);
        if (r.isObject()) r.setProperty(QStringLiteral("items"), js(answers.toVariantList()));
        return r;
    }

    // Card THREE-JS2: dn.readText / dn.readBytes. Only where the run allows reading files (Full permission, or the user's
    // own Script Editor); read only, at most kThreeReadLimit bytes, a file (not a folder).
    Q_INVOKABLE QJSValue readFile(const QString& pathIn, bool binary)
    {
        if (!enter()) return {};
        const char* what = binary ? "dn.readBytes" : "dn.readText";
        if (!m_opt.readFiles)
            return fail(QStringLiteral("%1: %2").arg(QLatin1String(what), m_opt.readFilesWhy.isEmpty()
                                                                             ? QStringLiteral("this script may not read files (it needs Full permission; a script node or a "
                                                                                              "code generator never reads files)")
                                                                             : m_opt.readFilesWhy));
        QString path = pathIn.trimmed();
        if (path.startsWith(QStringLiteral("~/"))) path = QDir::homePath() + path.mid(1);
        const QFileInfo fi(path);
        if (path.isEmpty() || !fi.isAbsolute()) return fail(QStringLiteral("%1: give the file's whole path (/Users/... or ~/...); got %2").arg(QLatin1String(what), pathIn));
        if (m_opt.readRefused)
            if (const QString why = m_opt.readRefused(fi.absoluteFilePath()); !why.isEmpty()) return fail(QStringLiteral("%1: %2").arg(QLatin1String(what), why));
        if (!fi.exists()) return fail(QStringLiteral("%1: no file %2").arg(QLatin1String(what), path));
        if (!fi.isFile()) return fail(QStringLiteral("%1: %2 is not a file").arg(QLatin1String(what), path));
        if (fi.size() > kThreeReadLimit)
            return fail(QStringLiteral("%1: %2 is %3 MB; at most %4 MB are read").arg(QLatin1String(what), path).arg(double(fi.size()) / 1048576.0, 0, 'f', 1).arg(kThreeReadLimit / 1048576));
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return fail(QStringLiteral("%1: %2 could not be opened: %3").arg(QLatin1String(what), path, f.errorString()));
        const QByteArray bytes = f.read(kThreeReadLimit + 1);
        notes << QStringLiteral("%1 read %2 (%3 bytes)").arg(QLatin1String(what), path).arg(bytes.size());
        if (binary) return m_engine.toScriptValue(bytes);
        return QJSValue(QString::fromUtf8(bytes));
    }

    // Card THREE-JS: dn.addThree's meshes (positions, normals, indices as ArrayBuffers) made into mesh objects, one undo
    // step, on a layer and in a group when asked; {made ..., triangles, dropped}.
    Q_INVOKABLE QJSValue threeMeshes(const QJSValue& items, const QJSValue& o)
    {
        if (!enter()) return {};
        const bool yUp = o.property(QStringLiteral("yUp")).toBool();
        const double scale = o.property(QStringLiteral("scale")).toNumber();
        if (!(scale > 0) || !std::isfinite(scale)) return fail(QStringLiteral("dn.addThree: scale is a number above 0"));
        struct One {
            std::unique_ptr<ON_Mesh> mesh;
            std::string name;
            ON_Color colour = ON_Color::UnsetColor;
        };
        std::vector<One> made;
        const int n = items.property(QStringLiteral("length")).toInt();
        long long triangles = 0;
        int dropped = 0, empty = 0;
        QString emptyWhy;
        for (int i = 0; i < n; ++i) {
            const QJSValue it = items.property(quint32(i));
            ThreeMeshData d;
            d.positions = it.property(QStringLiteral("p")).toVariant().toByteArray();
            d.normals = it.property(QStringLiteral("n")).toVariant().toByteArray();
            const QJSValue index = it.property(QStringLiteral("i"));
            if (!index.isNull() && !index.isUndefined()) {
                d.index = index.toVariant().toByteArray();
                if (d.index.isEmpty()) d.index = QByteArray(4, '\xff');  // an index with no corners: nothing, not every vertex
            }
            d.flip = it.property(QStringLiteral("flip")).toBool();
            ThreeMeshMade m = meshFromThree(d, yUp, scale);
            dropped += m.dropped;
            if (!m.mesh) {
                if (!empty++) emptyWhy = m.why;
                continue;
            }
            triangles += m.triangles;
            One one{std::move(m.mesh), it.property(QStringLiteral("name")).toString().toStdString(), ON_Color::UnsetColor};
            const QJSValue c = it.property(QStringLiteral("color"));
            if (c.isArray()) one.colour = ON_Color(c.property(0).toInt(), c.property(1).toInt(), c.property(2).toInt());
            made.push_back(std::move(one));
        }
        if (made.empty()) return fail(QStringLiteral("dn.addThree: no mesh with a triangle that has an area (%1)").arg(emptyWhy));
        Document& doc = m_host.doc();
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: three.js");
        int layer = -1;
        const QString layerName = o.property(QStringLiteral("layer")).toString();
        if (!layerName.trimmed().isEmpty()) layer = layerIndex(layerName, true);
        std::vector<ObjectId> ids;
        for (One& m : made) {
            const ObjectId id = doc.add(*m.mesh, layer);
            if (!id) continue;
            if (!m.name.empty()) doc.setObjectName(id, m.name);
            if (m.colour != ON_Color::UnsetColor) doc.setObjectColor(id, m.colour);
            ids.push_back(id);
        }
        if (o.property(QStringLiteral("grouped")).toBool() && ids.size() >= 2) {
            const QString g = o.property(QStringLiteral("group")).toString();
            const int gid = doc.newGroupId();
            const std::string gname = g.trimmed().isEmpty() ? doc.newGroupName() : g.toStdString();
            for (ObjectId id : ids) {
                std::vector<GroupRef> groups = doc.find(id)->groups;
                groups.push_back(GroupRef{gid, gname});
                doc.setGroups(id, groups);
            }
        }
        doc.endUndo();
        if (dropped) notes << QStringLiteral("dn.addThree: %1 triangle%2 with no area (or a corner twice) dropped").arg(dropped).arg(dropped == 1 ? "" : "s");
        if (empty) notes << QStringLiteral("dn.addThree: %1 mesh%2 had nothing left (%3)").arg(empty).arg(empty == 1 ? "" : "es", emptyWhy);
        QJSValue r = result(before);
        if (r.isObject()) {
            r.setProperty(QStringLiteral("triangles"), double(triangles));
            r.setProperty(QStringLiteral("dropped"), dropped);
        }
        return r;
    }
    double threeLoadMs = 0;  // card THREE-JS: how long three.js took to load in this engine (0: not loaded)

    // Card 48B (core/Proportion.h, docs/commands/proportions.md): proportion systems, analysis and control lines.
    // "systems", "system", "analyze" (writes only with draw: true), "generate", "example"; JSON in, JSON out.
    Q_INVOKABLE QJSValue proportions(const QString& op, const QJSValue& data)
    {
        const QJsonValue d = jsonOfJs(data);
        const std::string text = d.isString() ? QJsonDocument(QJsonArray{d}).toJson(QJsonDocument::Compact).toStdString()
                                              : QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString();
        std::optional<json::Value> args = json::parse(text);
        json::Value a = args ? *args : json::Value::object();
        if (d.isString() && a.isArray() && !a.items.empty()) a = a.items[0];
        if (!enter(proportion::scriptWrites(op.toStdString(), a))) return {};
        const json::Value out = proportion::scriptCall(m_host.doc(), op.toStdString(), a);
        if (out.isObject() && out.get("error")) return fail(QString::fromStdString(out.str("error")));
        return js(QJsonDocument::fromJson(QByteArray::fromStdString("[" + json::write(out) + "]")).array().at(0).toVariant());
    }

    // Card 48C (core/GrammarDoc.h, docs/commands/grammar.md): shape grammars and their derivations. JSON in, JSON out.
    Q_INVOKABLE QJSValue grammar(const QString& op, const QJSValue& data)
    {
        const QJsonValue d = jsonOfJs(data);
        const std::string text = QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString();
        std::optional<json::Value> args = json::parse(text);
        const json::Value a = args ? *args : json::Value::object();
        if (!enter(grammar::scriptWrites(op.toStdString()))) return {};
        const json::Value out = grammar::scriptCall(m_host.doc(), op.toStdString(), a);
        if (out.isObject() && out.get("error")) return fail(QString::fromStdString(out.str("error")));
        return js(QJsonDocument::fromJson(QByteArray::fromStdString("[" + json::write(out) + "]")).array().at(0).toVariant());
    }

    // Card 47A (core/Tracery.h, docs/commands/tracery.md): construction step graphs. Reading: "list", "get" (the graph's
    // lines, its JSON and how every step and product worked out), "svg" (a drawing), "ops" (the steps there are).
    // Writing (each applied at once: the graph kept in the document and its curves made again): "set" (the whole graph
    // from its text, or from an example: {example: "trefoil"}), "line" (one step or product added or replaced), "root"
    // ({name, value}), "remove" (a step or product, and what needs it), "delete" (the graph and its curves).
    Q_INVOKABLE QJSValue tracery(const QString& op, const QString& name, const QJSValue& data)
    {
        // Card 47B: "handles" (reading), "drag", "value", "hold", "release", "chain", "explode" (writing).
        const bool writes = op == QLatin1String("set") || op == QLatin1String("line") || op == QLatin1String("root") ||
                            op == QLatin1String("remove") || op == QLatin1String("delete") || op == QLatin1String("drag") ||
                            op == QLatin1String("value") || op == QLatin1String("hold") || op == QLatin1String("release") ||
                            op == QLatin1String("chain") || op == QLatin1String("explode") || op == QLatin1String("design") ||
                            op == QLatin1String("field") || op == QLatin1String("cut") || op == QLatin1String("map") ||  // card 47D
                            op == QLatin1String("patternset") || op == QLatin1String("unpattern") ||
                            op == QLatin1String("solid") || op == QLatin1String("unsolid") || op == QLatin1String("cutlines") ||  // card 47E
                            op == QLatin1String("setspec") ||  // card 47F
                            (op == QLatin1String("plate") && data.isObject() && data.property(QStringLiteral("path")).isString());
        if (!enter(writes)) return {};
        Document& doc = m_host.doc();
        const std::string n = name.toStdString();
        auto asJs = [this](const json::Value& v) {
            return js(QJsonDocument::fromJson(QByteArray::fromStdString(json::write(v))).toVariant());
        };
        if (op == QLatin1String("list")) {
            json::Value a = json::Value::array();
            for (const std::string& g : tracery::graphNames(doc)) a.push(json::Value::string(g));
            return asJs(a);
        }
        if (op == QLatin1String("ops")) {
            json::Value a = json::Value::array();
            for (const tracery::OpInfo& o : tracery::ops()) {
                json::Value x = json::Value::object();
                x.set("op", json::Value::string(o.op));
                x.set("form", json::Value::string(o.form));
                x.set("makes", json::Value::string(o.makes));
                x.set("summary", json::Value::string(o.summary));
                a.push(x);
            }
            return asJs(a);
        }
        // Card 47D (core/TraceryPattern.h): pattern fields, cut and map; the work is the core's patternCall.
        if (op == QLatin1String("field") || op == QLatin1String("cut") || op == QLatin1String("map") || op == QLatin1String("pattern") ||
            op == QLatin1String("patterns") || op == QLatin1String("patternset") || op == QLatin1String("unpattern")) {
            const QJsonValue d = jsonOfJs(data);
            json::Value dv = json::Value::object();
            if (d.isObject())
                if (auto v = json::parse(QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString())) dv = *v;
            const std::string pop = op == QLatin1String("unpattern") ? "delete" : op == QLatin1String("patternset") ? "set" : op.toStdString();
            const bool changes = pop == "field" || pop == "cut" || pop == "map" || pop == "set" || pop == "delete";
            const Snapshot before = snapshotOf(doc);
            std::string pwhy;
            const json::Value r = tracery::patternCall(doc, pop, n, dv, pwhy);
            if (!pwhy.empty()) return fail(QString::fromStdString(pwhy));
            if (!changes) return asJs(r);
            QJSValue out = result(before);
            if (out.isObject()) out.setProperty(QStringLiteral("pattern"), asJs(r));
            return out;
        }
        // Card 47F (core/TraceryPlate.h, core/TraceryAi.h): the construction plate and its replay stages, the four-stage
        // spec read and changed one field at a time (only what lies downstream made again), the relations.
        if (op == QLatin1String("plate") || op == QLatin1String("spec") || op == QLatin1String("setspec") || op == QLatin1String("relations")) {
            const QJsonValue d = jsonOfJs(data);
            json::Value dv = json::Value::object();
            if (d.isObject())
                if (auto v = json::parse(QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString())) dv = *v;
            std::string fwhy;
            json::Value r;
            if (op == QLatin1String("plate")) r = tracery::plateCall(doc, n, dv, fwhy);
            else if (op == QLatin1String("spec")) r = tracery::specJson(doc, n, fwhy);
            else if (op == QLatin1String("relations")) r = tracery::relationsCall(doc, n, dv.num("tol", 0), fwhy, ObjectId(dv.num("id", 0)));
            else {
                const Snapshot before = snapshotOf(doc);
                r = tracery::setSpecCall(doc, n, dv, fwhy);
                if (!fwhy.empty()) return fail(QString::fromStdString(fwhy));
                QJSValue out = result(before);
                if (out.isObject()) out.setProperty(QStringLiteral("spec"), asJs(r));
                return out;
            }
            if (!fwhy.empty()) return fail(QString::fromStdString(fwhy));
            return asJs(r);
        }
        // Card 47E (core/TracerySolid.h): solids grown from designs and patterns, manufacturing checks, cut lines.
        if (op == QLatin1String("solid") || op == QLatin1String("solids") || op == QLatin1String("unsolid") || op == QLatin1String("check") ||
            op == QLatin1String("cutlines")) {
            const QJsonValue d = jsonOfJs(data);
            json::Value dv = json::Value::object();
            if (d.isObject())
                if (auto v = json::parse(QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString())) dv = *v;
            const std::string sop = op == QLatin1String("unsolid") ? "deleteSolid" : op.toStdString();
            const bool changes = sop == "solid" || sop == "deleteSolid";
            const Snapshot before = snapshotOf(doc);
            std::string swhy;
            const json::Value r = tracery::solidCall(doc, sop, n, dv, swhy);
            if (!swhy.empty()) return fail(QString::fromStdString(swhy));
            if (!changes) return asJs(r);
            QJSValue out = result(before);
            if (out.isObject()) out.setProperty(QStringLiteral("solid"), asJs(r));
            return out;
        }
        // Card 47C: a motif's spec from {example, frame, motif, count, size, height, jambs, arch, lights, bar, layers, cusps,
        // depth, levels, hub} (an example first, then the fields given over it).
        auto specFrom = [&](const QJsonValue& d, std::string& w) -> std::optional<tracery::MotifSpec> {
            tracery::MotifSpec s;
            const QJsonObject o = d.toObject();
            if (o.contains(QStringLiteral("example"))) {
                auto ex = tracery::motifExample(o.value(QStringLiteral("example")).toString().toStdString());
                if (!ex) {
                    w = "no tracery example '" + o.value(QStringLiteral("example")).toString().toStdString() + "'";
                    return std::nullopt;
                }
                s = *ex;
            }
            auto word = [&](const char* k, const std::vector<std::string>& names, std::string& field) {
                if (!o.contains(QLatin1String(k))) return true;
                const std::string v = o.value(QLatin1String(k)).toString().toLower().toStdString();
                if (std::find(names.begin(), names.end(), v) == names.end()) {
                    w = std::string(k) + ": '" + v + "' is not one of them";
                    return false;
                }
                field = v;
                return true;
            };
            if (!word("frame", tracery::frameNames(), s.frame) || !word("motif", tracery::motifNames(), s.motif) || !word("arch", tracery::archNames(), s.arch))
                return std::nullopt;
            for (const char* k : {"count", "size", "height", "jambs", "lights", "bar", "layers", "depth", "levels", "hub"})
                if (o.contains(QLatin1String(k))) tracery::setSpecValue(s, k, o.value(QLatin1String(k)).toDouble());
            if (o.contains(QStringLiteral("cusps"))) s.cusps = o.value(QStringLiteral("cusps")).toVariant().toBool();
            const auto problems = tracery::checkSpec(s);
            if (!problems.empty()) {
                w = problems.front();
                return std::nullopt;
            }
            return s;
        };
        if (op == QLatin1String("motifs")) {
            json::Value o = json::Value::object();
            auto strs = [](const std::vector<std::string>& v) {
                json::Value a = json::Value::array();
                for (const std::string& x : v) a.push(json::Value::string(x));
                return a;
            };
            o.set("frames", strs(tracery::frameNames()));
            o.set("motifs", strs(tracery::motifNames()));
            o.set("arches", strs(tracery::archNames()));
            json::Value ex = json::Value::array();
            for (const std::string& e : tracery::motifExampleNames()) {
                json::Value x = json::Value::object();
                x.set("name", json::Value::string(e));
                x.set("note", json::Value::string(tracery::motifExampleNote(e)));
                json::Value sp = json::Value::object();
                for (const auto& [k, v] : tracery::specValues(*tracery::motifExample(e))) sp.set(k, json::Value::number(v));
                x.set("spec", sp);
                ex.push(x);
            }
            o.set("examples", ex);
            json::Value def = json::Value::object();
            for (const auto& [k, v] : tracery::specValues(tracery::MotifSpec{})) def.set(k, json::Value::number(v));
            o.set("defaults", def);
            o.set("designs", strs(tracery::designNames(doc)));
            return asJs(o);
        }
        if (op == QLatin1String("motif")) {  // expanded, not added: the steps, how they work out, the bars
            std::string w;
            auto s = specFrom(jsonOfJs(data), w);
            if (!s) return fail(QString::fromStdString(w));
            auto g = tracery::motifGraph(*s, n.empty() ? std::string("Motif") : n, &w);
            if (!g) return fail(QString::fromStdString(w));
            const tracery::Evaluation e = tracery::evaluate(*g);
            json::Value o = tracery::evaluationJson(*g, e);
            o.set("text", json::Value::string(tracery::toText(*g)));
            o.set("structure", json::Value::string(tracery::structureKey(*s)));
            const tracery::BarRegions r = tracery::trimBars(tracery::skeletonOf(e), s->bar, s->layers);
            json::Value b = json::Value::object();
            b.set("ok", json::Value::boolean(r.ok()));
            if (!r.ok()) b.set("why", json::Value::string(r.why));
            b.set("openings", json::Value::number(r.openings.empty() ? 0 : double(r.openings[0].size())));
            b.set("vanished", json::Value::number(r.vanished));
            o.set("bars", b);
            return asJs(o);
        }
        auto answer = [&](const tracery::Graph& g, const tracery::Evaluation& e) {
            json::Value o = tracery::evaluationJson(g, e);
            o.set("text", json::Value::string(tracery::toText(g)));
            json::Value ids = json::Value::array();
            for (const auto& [id, key] : tracery::productObjects(doc, g.name)) {
                json::Value c = json::Value::object();
                c.set("id", json::Value::number(double(id)));
                c.set("key", json::Value::string(key));
                ids.push(c);
            }
            o.set("objects", ids);
            if (const ObjectId bars = tracery::barsOf(doc, g.name)) {  // card 47C: a design's bars and options
                o.set("bars", json::Value::number(double(bars)));
                if (auto sp = tracery::specOf(g)) {
                    json::Value v = json::Value::object();
                    for (const auto& [k, x] : tracery::specValues(*sp)) v.set(k, json::Value::number(x));
                    o.set("spec", v);
                }
            }
            return o;
        };
        std::string why;
        if (!writes) {
            auto g = tracery::loadGraph(doc, n, &why);
            if (!g) return fail(QString::fromStdString(why));
            const tracery::Evaluation e = tracery::evaluate(*g);
            if (op == QLatin1String("svg")) {
                if (tracery::specOf(*g)) {  // card 47C: a motif's drawing with its bars
                    std::string w;
                    tracery::BarRegions r;
                    tracery::makeBars(*g, e, doc.absoluteTolerance(), w, &r);
                    if (r.ok()) return QJSValue(QString::fromStdString(tracery::barsSvg(*g, e, r, 800)));
                }
                return QJSValue(QString::fromStdString(tracery::drawingSvg(*g, e, 800)));
            }
            if (op == QLatin1String("handles")) {
                if (!data.isNull() && !data.isUndefined()) return asJs(tracery::handlesJson(*g, e, data.toString().toStdString()));
                json::Value all = json::Value::array();
                for (const tracery::Product& p : g->products) all.push(tracery::handlesJson(*g, e, p.name));
                return asJs(all);
            }
            if (op != QLatin1String("get")) return fail(QStringLiteral("dn.tracery: no operation '%1'").arg(op));
            json::Value o = answer(*g, e);
            o.set("graph", tracery::toJson(*g, false));
            return asJs(o);
        }
        if (op == QLatin1String("delete")) {
            const Snapshot before = snapshotOf(doc);
            // Card 58H (batch46 line 214): the graph, its curves and the design's bars in one undo step (the bars were
            // removed after the graph's own step had closed, so undo brought the graph back without them).
            const bool own = !doc.recording();
            if (own) doc.beginUndo("code: tracery");
            const bool found = tracery::deleteGraph(doc, n, "code: tracery");
            if (found)
                if (const ObjectId bars = tracery::barsOf(doc, n)) doc.remove(bars);  // card 47C: a design's bars go too
            if (own) doc.endUndo();
            if (!found) return fail(QStringLiteral("no tracery graph %1").arg(name));
            return result(before);
        }
        if (op == QLatin1String("design")) {  // card 47C: a design added as the Tracery command adds it
            std::string w;
            const QJsonValue d = jsonOfJs(data);
            auto s = specFrom(d, w);
            if (!s) return fail(QString::fromStdString(w));
            const std::string gname = n.empty() ? tracery::nextDesignName(doc) : n;
            if (tracery::loadGraph(doc, gname)) return fail(QStringLiteral("there is a tracery graph %1 already").arg(QString::fromStdString(gname)));
            auto g = tracery::motifGraph(*s, gname, &w);
            if (!g) return fail(QString::fromStdString(w));
            ON_3dPoint at = ON_3dPoint::Origin;
            const QJsonArray a = d.toObject().value(QStringLiteral("at")).toArray();
            if (a.size() >= 2) at = ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0);
            g->plane = ON_Plane(at, ON_3dVector::XAxis, ON_3dVector::YAxis);
            const Snapshot before = snapshotOf(doc);
            const tracery::DesignResult r = tracery::addDesign(doc, *g, "code: tracery", historyRecording());
            if (!r.ok) return fail(QString::fromStdString(r.summary));
            QJSValue out = result(before);
            if (out.isObject()) {
                out.setProperty(QStringLiteral("name"), QString::fromStdString(gname));
                out.setProperty(QStringLiteral("bars"), double(r.bars));
                out.setProperty(QStringLiteral("summary"), QString::fromStdString(r.summary));
                out.setProperty(QStringLiteral("tracery"), asJs(answer(r.apply.graph, r.apply.eval)));
            }
            return out;
        }
        if (op == QLatin1String("explode")) {  // card 47B: one way, to plain NURBS
            const Snapshot before = snapshotOf(doc);
            const int k = tracery::explodeGraph(doc, n, "code: tracery explode");
            if (k < 0) return fail(QStringLiteral("no tracery graph %1").arg(name));
            QJSValue out = result(before);
            if (out.isObject()) out.setProperty(QStringLiteral("exploded"), k);
            return out;
        }
        std::string dragNote;
        std::optional<tracery::Graph> g;
        if (op == QLatin1String("set")) {
            const QJsonValue d = jsonOfJs(data);
            const QJsonObject dobj = d.toObject();
            if (d.isObject() && (dobj.contains(QStringLiteral("arch")) || dobj.contains(QStringLiteral("volute")) || dobj.contains(QStringLiteral("moulding")))) {
                // card 48A: an arch, a volute or a moulding section by its spec (the commands' options)
                auto numOf = [](const QJsonObject& o, const char* k, double dflt) { return o.value(QLatin1String(k)).toDouble(dflt); };
                auto xyOf = [](const QJsonObject& o) {
                    const QJsonArray a = o.value(QStringLiteral("at")).toArray();
                    return tracery::Vec2{a.size() > 0 ? a[0].toDouble() : 0, a.size() > 1 ? a[1].toDouble() : 0};
                };
                if (dobj.contains(QStringLiteral("arch"))) {
                    const QJsonObject o = dobj.value(QStringLiteral("arch")).toObject();
                    tracery::ArchSpec a;
                    a.type = o.value(QStringLiteral("type")).toString(QStringLiteral("equilateral")).toStdString();
                    a.span = numOf(o, "span", 100);
                    a.rise = numOf(o, "rise", 0);
                    a.ratio = numOf(o, "ratio", 0);
                    a.lower = numOf(o, "lower", 0);
                    a.depth = numOf(o, "depth", 0);
                    a.angle = numOf(o, "angle", 0);
                    a.at = xyOf(o);
                    g = tracery::archGraph(a, n, &why);
                } else if (dobj.contains(QStringLiteral("volute"))) {
                    const QJsonObject o = dobj.value(QStringLiteral("volute")).toObject();
                    tracery::VoluteSpec v;
                    v.turns = int(numOf(o, "turns", 3));
                    v.ratio = numOf(o, "ratio", 0.65);  // card 58A
                    v.radius = numOf(o, "radius", 80);
                    v.eye = numOf(o, "eye", 10);
                    v.left = o.value(QStringLiteral("hand")).toString().toLower() == QLatin1String("left");
                    v.at = xyOf(o);
                    g = tracery::voluteGraph(v, n, &why);
                } else {
                    const QJsonObject o = dobj.value(QStringLiteral("moulding")).toObject();
                    tracery::MouldingSpec m;
                    m.profile = o.value(QStringLiteral("profile")).toString(QStringLiteral("cornice")).toStdString();
                    m.stack = o.value(QStringLiteral("stack")).toString().toStdString();
                    m.module = numOf(o, "module", 10);
                    m.at = xyOf(o);
                    g = tracery::mouldingGraph(m, n, &why);
                }
                if (!g) return fail(QString::fromStdString(why));
            } else if (d.isObject() && d.toObject().contains(QStringLiteral("example"))) {
                const std::string ex = d.toObject().value(QStringLiteral("example")).toString().toStdString();
                g = tracery::example(ex);
                if (!g) return fail(QStringLiteral("no tracery example %1").arg(QString::fromStdString(ex)));
            } else if (d.isString()) {
                g = tracery::fromText(d.toString().toStdString(), n, &why);
            } else if (d.isObject()) {
                auto v = json::parse(QJsonDocument(d.toObject()).toJson(QJsonDocument::Compact).toStdString(), &why);
                if (v) g = tracery::fromJson(*v, &why);
            } else
                why = "dn.tracery.set(name, text) takes the graph's lines (or {example: 'trefoil'})";
            if (!g) return fail(QString::fromStdString(why));
            if (auto old = tracery::loadGraph(doc, n)) g->last = old->last;  // the last valid values kept
        } else {
            g = tracery::loadGraph(doc, n, &why);
            if (!g) return fail(QString::fromStdString(why));
            const QJsonValue d = jsonOfJs(data);
            bool ok = true;
            if (op == QLatin1String("line")) ok = tracery::putLine(*g, d.toString().toStdString(), &why);
            else if (op == QLatin1String("root")) {
                const QJsonObject o = d.toObject();
                const QJsonValue v = o.value(QStringLiteral("value"));
                std::string value;
                if (v.isArray() && v.toArray().size() == 2) value = std::to_string(v.toArray()[0].toDouble()) + "," + std::to_string(v.toArray()[1].toDouble());
                else if (v.isDouble()) value = std::to_string(v.toDouble());
                else value = v.toString().toStdString();
                ok = tracery::setRoot(*g, o.value(QStringLiteral("name")).toString().toStdString(), value, &why);
            } else if (op == QLatin1String("remove")) {
                ok = tracery::removeNamed(*g, d.toString().toStdString());
                if (!ok) why = "no step or product " + d.toString().toStdString();
            } else {
                // card 47B: what a drag does
                const QJsonObject o = d.toObject();
                auto str = [&](const char* k) { return o.value(QLatin1String(k)).toString().toStdString(); };
                auto xy = [&](const QJsonValue& v, tracery::Vec2& out) {
                    const QJsonArray a = v.toArray();
                    if (a.size() < 2) return false;
                    out = {a.at(0).toDouble(), a.at(1).toDouble()};
                    return true;
                };
                if (op == QLatin1String("drag")) {
                    tracery::Vec2 to;
                    if (!xy(o.value(QStringLiteral("to")), to)) return fail(QStringLiteral("dn.tracery.drag(name, key, handle, [x, y], {release, snap, snapRadius})"));
                    tracery::DragOptions dop;
                    dop.snap = o.value(QStringLiteral("snap")).toBool(true);
                    dop.snapRadius = o.value(QStringLiteral("snapRadius")).toDouble(0);
                    const QJsonValue rel = o.value(QStringLiteral("release"));
                    if (rel.isBool()) dop.release = rel.toBool() ? "*" : "";
                    else dop.release = rel.toString().toStdString();
                    auto r = tracery::dragTo(*g, str("key"), str("handle"), to, dop, &dragNote, &why);
                    ok = r.has_value();
                    if (ok) *g = *r;
                } else if (op == QLatin1String("value")) {
                    std::vector<double> v;
                    for (const QJsonValue& x : o.value(QStringLiteral("value")).toArray()) v.push_back(x.toDouble());
                    ok = tracery::setHandleValue(*g, str("key"), str("handle"), v, &why);
                } else if (op == QLatin1String("hold")) {
                    std::string hold = str("hold");
                    if (hold == "next") hold = tracery::nextHold(*g, str("product"));
                    ok = !hold.empty() && tracery::switchHold(*g, str("product"), hold, &why);
                    if (hold.empty()) why = str("product") + " cannot switch its hold";
                } else if (op == QLatin1String("release")) {
                    ok = tracery::releaseRelation(*g, str("circle"), str("object"), &why);
                } else if (op == QLatin1String("chain")) {
                    tracery::Vec2 start;
                    std::vector<tracery::Vec2> ends;
                    for (const QJsonValue& x : o.value(QStringLiteral("ends")).toArray()) {
                        tracery::Vec2 p;
                        if (xy(x, p)) ends.push_back(p);
                    }
                    if (!xy(o.value(QStringLiteral("start")), start) || ends.empty())
                        return fail(QStringLiteral("dn.tracery.chain(name, {prefix, start: [x, y], angle, ends: [[x, y], ...]})"));
                    const std::string prefix = o.contains(QStringLiteral("prefix")) ? str("prefix") : std::string("chain");
                    ok = tracery::addChain(*g, prefix, start, o.value(QStringLiteral("angle")).toDouble(0), ends, &why);
                }
            }
            if (!ok) return fail(QString::fromStdString(why));
        }
        g->name = n;
        tracery::Graph probe;
        probe.items.push_back({n, "number", {"0"}, {}, {}});
        if (!tracery::validate(probe).empty()) return fail(QStringLiteral("'%1' is not a usable graph name").arg(name));
        const Snapshot before = snapshotOf(doc);
        const tracery::ApplyResult r = tracery::applyGraph(doc, *g, "code: tracery");
        QJSValue out = result(before);
        if (out.isObject()) {
            out.setProperty(QStringLiteral("tracery"), asJs(answer(r.graph, r.eval)));
            out.setProperty(QStringLiteral("summary"), QString::fromStdString(r.summary));
            if (!dragNote.empty()) out.setProperty(QStringLiteral("note"), QString::fromStdString(dragNote));
        }
        return out;
    }

    // Reading: every object's row (light), one object's details, a solid's faces and edges.
    Q_INVOKABLE QJSValue scene()
    {
        if (!enter(false)) return {};
        QJsonArray out;
        const Document& doc = m_host.doc();
        for (const Object& o : doc.objects()) {
            QJsonObject r{{"id", qint64(o.id)}, {"kind", QString::fromStdString(objectKindName(*o.geometry))}, {"family", familyOf(*o.geometry)}};
            if (!o.name.empty()) r[QStringLiteral("name")] = QString::fromStdString(o.name);
            r[QStringLiteral("layer")] = QString::fromStdString(layerFullName(doc, o.layer));
            const QJsonObject box = toQt(boxInfo(objectBox(doc, o)).json());
            for (auto it = box.begin(); it != box.end(); ++it) r[it.key()] = it.value();
            if (o.hidden) r[QStringLiteral("hidden")] = true;
            if (doc.isSelected(o.id)) r[QStringLiteral("selected")] = true;
            if (!o.tags.empty()) {
                QJsonArray t;
                for (const auto& s : o.tags) t.append(QString::fromStdString(s));
                r[QStringLiteral("tags")] = t;
            }
            if (!o.groups.empty()) r[QStringLiteral("group")] = QString::fromStdString(o.groups.back().name);
            out.append(r);
        }
        return js(out.toVariantList());
    }

    // ---- card 38A: evaluating curves and surfaces (the script node reads its geometry with these). Card 39D: the
    // computing is core/GeometryEval's, shared with the Python script node's dn.
    Q_INVOKABLE QJSValue curveAt(double id, double t, bool normalized)
    {
        if (!enter(false)) return {};
        const ON_Curve* c = curveOf(id);
        if (!c) return {};
        json::Value out;
        std::string why;
        if (!geval::curveAt(*c, t, normalized, out, why)) return fail(QStringLiteral("curveAt: %1").arg(QString::fromStdString(why)));
        return js(variantOf(out));
    }

    Q_INVOKABLE QJSValue curveDomain(double id)
    {
        if (!enter(false)) return {};
        const ON_Curve* c = curveOf(id);
        if (!c) return {};
        return js(variantOf(geval::curveDomain(*c)));
    }

    // The parameter at this arc length from the curve's start (or the length from its start to t: lengthTo).
    Q_INVOKABLE QJSValue curveLengthParam(double id, double length, bool lengthTo)
    {
        if (!enter(false)) return {};
        const ON_Curve* c = curveOf(id);
        if (!c) return {};
        if (lengthTo) return js(geval::lengthAt(*c, length));
        return js(geval::parametersAtLengths(*c, {length}).front());
    }

    Q_INVOKABLE QJSValue surfaceAt(double id, double u, double v, bool normalized, int face)
    {
        if (!enter(false)) return {};
        std::unique_ptr<ON_Brep> holder;
        const ON_Surface* srf = surfaceOf(id, face, holder);
        if (!srf) return {};
        json::Value out;
        std::string why;
        if (!geval::surfaceAt(*srf, u, v, normalized, out, why)) return fail(QStringLiteral("surfaceAt: %1").arg(QString::fromStdString(why)));
        return js(variantOf(out));
    }

    Q_INVOKABLE QJSValue surfaceDomain(double id, int face)
    {
        if (!enter(false)) return {};
        std::unique_ptr<ON_Brep> holder;
        const ON_Surface* srf = surfaceOf(id, face, holder);
        if (!srf) return {};
        return js(variantOf(geval::surfaceDomain(*srf)));
    }

    // The point on an object closest to a point: on a curve {point, t, distance}; on a surface (or a polysurface's
    // nearest face) {point, u, v, normal, face, distance}; on a mesh {point, distance}.
    Q_INVOKABLE QJSValue closestPoint(double id, const QJSValue& pointJs)
    {
        if (!enter(false)) return {};
        const Object* o = m_host.doc().find(ObjectId(id));
        if (!o) return fail(QStringLiteral("closestPoint: no object %1").arg(qint64(id)));
        const QJsonArray a = jsonOfJs(pointJs).toArray();
        if (a.size() < 2) return fail(QStringLiteral("closestPoint: the point is [x, y, z]"));
        const ON_3dPoint q(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0.0);
        json::Value out;
        std::string why;
        if (!geval::ClosestPoint(*o->geometry).at(q, out, why)) return fail(QStringLiteral("closestPoint: %1").arg(QString::fromStdString(why)));
        return js(variantOf(out));
    }

    // Roadmap item 10 (dn.rebuildMesh): how far a mesh's vertices (at most `most`, spread evenly over them) lie from the
    // objects rebuilt from it: {deviation, checked, vertices, faces}. Reads only.
    Q_INVOKABLE QJSValue meshOff(double sourceId, const QJSValue& idsJs, double most)
    {
        if (!enter(false)) return {};
        const Object* src = m_host.doc().find(ObjectId(sourceId));
        const ON_Mesh* mesh = src ? ON_Mesh::Cast(src->geometry.get()) : nullptr;
        if (!mesh) return fail(QStringLiteral("rebuildMesh: object %1 is not a mesh").arg(qint64(sourceId)));
        std::vector<const ON_Geometry*> made;
        for (const QJsonValue v : jsonOfJs(idsJs).toArray())
            if (const Object* o = m_host.doc().find(ObjectId(v.toDouble()))) made.push_back(o->geometry.get());
        const int nv = mesh->VertexCount(), want = std::clamp(int(most), 1, 20000), step = std::max(1, nv / want);
        std::vector<ON_3dPoint> pts;
        const bool dbl = mesh->HasDoublePrecisionVertices();
        for (int i = 0; i < nv; i += step) pts.push_back(dbl ? mesh->m_dV[i] : ON_3dPoint(mesh->m_V[i]));
        int counted = 0;
        const double off = farthestFromMade(made, pts, m_host.doc().absoluteTolerance(), counted);
        QVariantMap out;
        if (off >= 0 && counted) out.insert(QStringLiteral("deviation"), off);
        out.insert(QStringLiteral("checked"), counted);
        out.insert(QStringLiteral("vertices"), nv);
        out.insert(QStringLiteral("faces"), mesh->FaceCount());
        return js(out);
    }

    // Card CODEGEN2: where a plane cuts an object (its display mesh, as clipping sections cut it), as polylines of points,
    // read only (nothing is added). The plane: {origin, normal} or one of {x: n}, {y: n}, {z: n}. Each loop {points,
    // closed, length, min, max}.
    Q_INVOKABLE QJSValue section(double id, const QJSValue& planeJs)
    {
        if (!enter(false)) return {};
        const Object* o = m_host.doc().find(ObjectId(id));
        if (!o) return fail(QStringLiteral("section: no object %1").arg(qint64(id)));
        const QJsonObject p = jsonOfJs(planeJs).toObject();
        ON_3dPoint origin(0, 0, 0);
        ON_3dVector normal(0, 0, 0);
        auto vec = [&](const char* k, ON_3dPoint& out) {
            const QJsonArray a = p.value(QLatin1String(k)).toArray();
            if (a.size() < 2) return false;
            out = ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0.0);
            return true;
        };
        if (p.value(QStringLiteral("x")).isDouble()) origin.x = p.value(QStringLiteral("x")).toDouble(), normal = ON_3dVector(1, 0, 0);
        else if (p.value(QStringLiteral("y")).isDouble()) origin.y = p.value(QStringLiteral("y")).toDouble(), normal = ON_3dVector(0, 1, 0);
        else if (p.value(QStringLiteral("z")).isDouble()) origin.z = p.value(QStringLiteral("z")).toDouble(), normal = ON_3dVector(0, 0, 1);
        else {
            ON_3dPoint n;
            if (!vec("origin", origin) || !vec("normal", n))
                return fail(QStringLiteral("section: the plane is {origin: [x, y, z], normal: [x, y, z]} or {x: n}, {y: n}, {z: n}"));
            normal = ON_3dVector(n);
        }
        if (!normal.Unitize()) return fail(QStringLiteral("section: the normal has no length"));
        const auto cut = cachedSection(o->geometry, ON_Plane(origin, normal));
        QJsonArray out;
        if (cut)
            for (const auto& loop : cut->loops) {
                if (loop.size() < 2) continue;
                QJsonArray pts;
                ON_BoundingBox bb;
                double length = 0;
                for (size_t i = 0; i < loop.size(); ++i) {
                    pts.append(QJsonArray{loop[i].x, loop[i].y, loop[i].z});
                    bb.Set(loop[i], bb.IsValid());
                    if (i) length += loop[i].DistanceTo(loop[i - 1]);
                }
                out.append(QJsonObject{{"points", pts},
                                       {"closed", loop.size() > 2 && loop.front().DistanceTo(loop.back()) <= 1e-9 * (1 + bb.Diagonal().Length())},
                                       {"length", length},
                                       {"min", QJsonArray{bb.m_min.x, bb.m_min.y, bb.m_min.z}},
                                       {"max", QJsonArray{bb.m_max.x, bb.m_max.y, bb.m_max.z}}});
            }
        return js(out.toVariantList());
    }

    // The curve across a surface at one parameter: dir 'u' runs along u (at v = t), 'v' along v (at u = t). Added to the
    // model; the result's id is it.
    Q_INVOKABLE QJSValue isocurve(double id, const QString& dir, double t, bool normalized, int face)
    {
        if (!enter()) return {};
        std::unique_ptr<ON_Brep> holder;
        const ON_Surface* srf = surfaceOf(id, face, holder);
        if (!srf) return {};
        std::string why;
        std::unique_ptr<ON_Curve> curve = geval::isocurve(*srf, dir.startsWith(u'v', Qt::CaseInsensitive), t, normalized, why);
        if (!curve) return fail(QStringLiteral("isocurve: %1").arg(QString::fromStdString(why)));
        Document& doc = m_host.doc();
        const Snapshot before = snapshotOf(doc);
        doc.beginUndo("code: isocurve");
        doc.add(*curve);
        doc.endUndo();
        return result(before);
    }

    Q_INVOKABLE QJSValue info(double id)
    {
        if (!enter(false)) return {};
        const Object* o = m_host.doc().find(ObjectId(id));
        if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id)));
        QJsonObject d = toQt(objectDetails(m_host.doc(), *o).json());
        const QJsonObject row = rowOf(m_host.doc(), *o);
        for (auto it = row.begin(); it != row.end(); ++it) d[it.key()] = it.value();
        return js(d.toVariantMap());
    }

    Q_INVOKABLE QJSValue parts(double id, const QString& kind, const QJSValue& whereJs)
    {
        if (!enter(false)) return {};
        const Document& doc = m_host.doc();
        const Object* o = doc.find(ObjectId(id));
        if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id)));
        const bool faces = kind.startsWith(u'f');
        const PartKind k = faces ? PartKind::Face : kind.startsWith(u'v') ? PartKind::Vertex : PartKind::Edge;
        PartsFilter filter;
        const QJsonValue where = jsonOfJs(whereJs);
        if (!where.isUndefined() && !where.isNull()) {
            const auto w = json::parse(compact(where).toStdString());
            std::string why;
            std::unique_ptr<ON_Brep> holder;
            if (const ON_Brep* b = hasMeshSubDParts(*o->geometry) ? nullptr : polysurfaceOf(*o, holder); b && k != PartKind::Vertex) {
                filter.only = brepPartsWhere(*b, faces, w ? *w : json::Value(), doc.absoluteTolerance(), &why);
            } else if (const auto t = partTopo(*o)) {
                filter.only = partsWhere(*t, k, w ? *w : json::Value(), &why);
            } else {
                why = "where picks a solid's, mesh's or SubD's parts";
            }
            if (!filter.only) return fail(QStringLiteral("where: %1").arg(QString::fromStdString(why)));
        }
        const Info info = hasMeshSubDParts(*o->geometry) ? listMeshSubDParts(doc, *o, k, 0, kMaxRows, filter)
                          : faces                        ? listFaces(doc, *o, 0, kMaxRows, filter)
                                                         : listEdges(doc, *o, 0, kMaxRows, filter);
        const QJsonObject r = toQt(info.json());
        if (r.contains(QStringLiteral("error"))) return fail(r.value(QStringLiteral("error")).toString());
        const QString listKey = faces ? QStringLiteral("faces") : k == PartKind::Vertex ? QStringLiteral("vertices") : QStringLiteral("edges");
        QJsonArray rows = r.value(listKey).toArray();
        if (rows.isEmpty())
            for (auto it = r.begin(); it != r.end(); ++it)
                if (it.value().isArray() && !it.value().toArray().isEmpty() && it.value().toArray().first().isObject()) rows = it.value().toArray();
        return js(rows.toVariantList());
    }

    // A face (or faces) of a solid pushed out or in, joining or carving what it reaches.
    Q_INVOKABLE QJSValue pushFace(double id, const QJSValue& facesJs, double distance, bool join)
    {
        if (!enter()) return {};
        std::vector<int> faces;
        const QJsonValue f = jsonOfJs(facesJs);
        if (f.isArray())
            for (const auto& v : f.toArray()) faces.push_back(v.toInt(-1));
        else faces.push_back(f.toInt(-1));
        Document& doc = m_host.doc();
        const Snapshot before = snapshotOf(doc);
        const FaceDragApplied a = pushFaces(doc, ObjectId(id), faces, distance, join ? PushBoolean::Auto : PushBoolean::None);
        if (!a.changed) return fail(QStringLiteral("pushFace: %1").arg(QString::fromStdString(a.why)));
        return result(before);
    }

    // One of DNURBS's MCP tools (intent, nodes, check ...): its answer's text, and what it made, changed and removed.
    Q_INVOKABLE QJSValue tool(const QString& name, const QJSValue& argsJs)
    {
        if (!enter()) return {};
        static const QStringList allowed = {QStringLiteral("intent"),         QStringLiteral("nodes"),         QStringLiteral("check"),
                                            QStringLiteral("find_objects"),   QStringLiteral("relations"),     QStringLiteral("list_features"),
                                            QStringLiteral("read_building"),  QStringLiteral("name_object"),   QStringLiteral("set_history_value"),
                                            QStringLiteral("describe_command"), QStringLiteral("find_commands"), QStringLiteral("describe_node"),
                                            QStringLiteral("nodes_kinds"),    QStringLiteral("view_proportions"), QStringLiteral("list_vertices"),
                                            QStringLiteral("describe_style"), QStringLiteral("find_styles"),  // card 49A
                                            QStringLiteral("describe_component"),  // card 50A
                                            QStringLiteral("schedule")};  // card 51B
        if (!allowed.contains(name))
            return fail(QStringLiteral("dn.tool: %1 is not offered to scripts (these are: %2)").arg(name, allowed.join(QStringLiteral(", "))));
        QJsonObject args = jsonOfJs(argsJs).toObject();
        if (name == u"nodes") {
            const QString op = args.value(QStringLiteral("op")).toString();
            if (op == u"save" || op == u"load" || op == u"script")
                return fail(QStringLiteral("nodes op=%1 works with files or runs Python: not from a script").arg(op));
        }
        if (args.contains(QStringLiteral("dry_run"))) return fail(QStringLiteral("dn.tool: no dry_run inside a script (run_code's dry_run previews the whole script)"));
        Document& doc = m_host.doc();
        const Snapshot before = snapshotOf(doc);
        const std::optional<QJsonObject> r = m_host.tool(name, args);
        if (!r) return fail(QStringLiteral("dn.%1 works in Sophicfire's window only (not here)").arg(name == u"intent" ? QStringLiteral("intent") : QStringLiteral("tool(\"%1\")").arg(name)));
        QString text;
        for (const auto& c : r->value(QStringLiteral("content")).toArray()) text += c.toObject().value(QStringLiteral("text")).toString();
        if (r->contains(QStringLiteral("text"))) text = r->value(QStringLiteral("text")).toString();
        if (r->value(QStringLiteral("isError")).toBool() || text.startsWith(QStringLiteral("error:"))) {
            QString why = text.section(QLatin1Char('\n'), 0, 2).trimmed();
            if (why.startsWith(QStringLiteral("error:"))) why = why.mid(6).trimmed();
            return failAfter(QStringLiteral("%1: %2").arg(name, why));
        }
        QJSValue v = result(before);
        v.setProperty(QStringLiteral("text"), text);
        return v;
    }

    // A control request the window answers (check ...).
    Q_INVOKABLE QJSValue request(const QJSValue& reqJs)
    {
        if (!enter(false)) return {};
        const QJsonObject req = jsonOfJs(reqJs).toObject();
        const QString cmd = req.value(QStringLiteral("cmd")).toString();
        if (cmd != u"check") return fail(QStringLiteral("request: only check"));
        const std::optional<QJsonObject> r = m_host.request(req);
        if (!r) return fail(QStringLiteral("dn.check works in Sophicfire's window only (not here)"));
        if (!r->value(QStringLiteral("ok")).toBool(true)) return fail(QStringLiteral("check: %1").arg(r->value(QStringLiteral("error")).toString()));
        return js(r->toVariantMap());
    }

    // dn.render: a request for the render window (render_window's arguments), kept for the window to do after the run.
    Q_INVOKABLE QJSValue render(const QJSValue& reqJs)
    {
        if (!enter(false)) return {};
        if (const std::string why = m_host.renderWhy(); !why.empty()) return fail(QStringLiteral("dn.render: %1").arg(QString::fromStdString(why)));
        const QJsonObject req = jsonOfJs(reqJs).toObject();
        const QString op = req.value(QStringLiteral("op")).toString();
        static const QStringList offered = {QStringLiteral("open"),   QStringLiteral("set_scene"), QStringLiteral("material"), QStringLiteral("environment"),
                                            QStringLiteral("camera"), QStringLiteral("play"),      QStringLiteral("close")};
        if (!offered.contains(op))
            return fail(QStringLiteral("dn.render: %1 is not offered to scripts (these are: %2; pictures, videos and status: the render_window tool "
                                       "after the script)").arg(op.isEmpty() ? QStringLiteral("no op") : op, offered.join(QStringLiteral(", "))));
        if (op == u"set_scene" && req.value(QStringLiteral("code")).toString().trimmed().isEmpty() && req.value(QStringLiteral("scene")).toString().trimmed().isEmpty())
            return fail(QStringLiteral("dn.render.scene takes the scene's code (an ES module, export default function setup(sf) {...}) or Studio, Daylight, Waterfront or Night"));
        if (op == u"material" && !req.contains(QStringLiteral("material")) && !req.contains(QStringLiteral("texture")))
            return fail(QStringLiteral("dn.render.material takes the objects and a ready material's name (or {texture: path, tile: [w, h]})"));
        if (renderRequests.size() >= 40) return fail(QStringLiteral("dn.render: more than 40 requests in one script"));
        renderRequests.append(req);
        return QJSValue(true);
    }
    QJsonArray renderRequests;

    Q_INVOKABLE void print(const QString& text)
    {
        if (m_printedChars > 40000) return;
        m_printedChars += text.size();
        printed << (m_printedChars > 40000 ? text.left(2000) + QStringLiteral(" ... (printing stops here: 40000 characters)") : text);
    }

    Q_INVOKABLE double tolerance() { return m_host.doc().absoluteTolerance(); }

    // How the model's units are named ("millimeters" ...).
    Q_INVOKABLE QString unitName()
    {
        const ON_wString s = ON_UnitSystem(m_host.doc().units()).UnitSystemName();
        return QString::fromWCharArray(static_cast<const wchar_t*>(s));
    }

    bool deadlinePassed() const { return m_clock.elapsed() > qint64(m_opt.seconds * 1000); }
    // Card 40A: a session's call starts its time again (each call of the Python node's dn has the time limit).
    void restartClock() { m_clock.restart(); }
    void resetPoints() { m_points = 0; }  // card 40A: a JavaScript node's next item counts its own

private:
    Host& m_host;
    // A value as the script sees it, its lists real arrays (Qt 6.8 gives lists made from a QVariantList without map and filter).
    QJSValue js(const QVariant& v)
    {
        if (v.metaType().id() == QMetaType::QJsonValue || v.metaType().id() == QMetaType::QJsonArray || v.metaType().id() == QMetaType::QJsonObject)
            return js(v.toJsonValue().toVariant());
        if (v.metaType().id() == QMetaType::QVariantList) {
            const QVariantList list = v.toList();
            QJSValue out = m_engine.newArray(uint(list.size()));
            for (qsizetype i = 0; i < list.size(); ++i) out.setProperty(quint32(i), js(list[i]));
            return out;
        }
        if (v.metaType().id() == QMetaType::QVariantMap) {
            const QVariantMap map = v.toMap();
            QJSValue out = m_engine.newObject();
            for (auto it = map.begin(); it != map.end(); ++it) out.setProperty(it.key(), js(it.value()));
            return out;
        }
        return m_engine.toScriptValue(v);
    }

    QJSEngine& m_engine;
    QJSValue m_three;  // card THREE-JS: the module, once loaded
    QJSValue m_threeLib;  // card THREE-JS2: code/CodeThreeLib.cpp's function, once evaluated
    QHash<QString, QJSValue> m_addons;  // card THREE-JS2: add-ons loaded, by file
    const RunOptions& m_opt;
    const Snapshot& m_start;
    QElapsedTimer m_clock;
    qsizetype m_printedChars = 0;
    long long m_points = 0;

    const ON_Curve* curveOf(double id)
    {
        const Object* o = m_host.doc().find(ObjectId(id));
        if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id))), nullptr;
        const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
        if (!c) return fail(QStringLiteral("object %1 is not a curve").arg(qint64(id))), nullptr;
        return c;
    }
    // A surface, or one face of a polysurface (face 0 unless given).
    const ON_Surface* surfaceOf(double id, int face, std::unique_ptr<ON_Brep>& holder)
    {
        const Object* o = m_host.doc().find(ObjectId(id));
        if (!o) return fail(QStringLiteral("no object %1").arg(qint64(id))), nullptr;
        std::string why;
        const ON_Surface* s = geval::surfaceOf(*o->geometry, face, holder, why);
        if (!s) return fail(QStringLiteral("object %1 %2").arg(qint64(id)).arg(QString::fromStdString(why))), nullptr;
        return s;
    }
    // A core JSON value (GeometryEval's answers) as JavaScript gets it.
    static QVariant variantOf(const json::Value& v)
    {
        switch (v.kind) {
        case json::Value::Kind::Bool: return v.b;
        case json::Value::Kind::Number: return v.n;
        case json::Value::Kind::String: return QString::fromStdString(v.s);
        case json::Value::Kind::Array: {
            QVariantList l;
            for (const json::Value& x : v.items) l.append(variantOf(x));
            return l;
        }
        case json::Value::Kind::Object: {
            QVariantMap m;
            for (const auto& [k, x] : v.fields) m.insert(QString::fromStdString(k), variantOf(x));
            return m;
        }
        default: return {};
        }
    }

    static QJsonArray idsJson(const std::vector<ObjectId>& ids)
    {
        QJsonArray a;
        for (ObjectId id : ids) a.append(qint64(id));
        return a;
    }

    // Every call that works on the model: counted, refused when the run was stopped or its time is up.
    bool enter(bool changes = true)
    {
        (void)changes;
        ++calls;
        if (stopped || deadlinePassed()) {
            m_engine.throwError(QJSValue::GenericError, stopWhy.isEmpty() ? QStringLiteral("the time limit (%1 s) was reached").arg(m_opt.seconds) : stopWhy);
            return false;
        }
        if (m_host.runner().active() && m_host.runner().busy()) {
            m_engine.throwError(QJSValue::GenericError, QStringLiteral("a command is busy"));
            return false;
        }
        return true;
    }

    QJSValue fail(const QString& why)
    {
        m_engine.throwError(QJSValue::GenericError, why);
        return {};
    }
    // A failure after the model may have changed: the run is taken back anyway when the script does not catch it.
    QJSValue failAfter(const QString& why) { return fail(why); }

    // The last lines the running command said (its reasons), newest last.
    static QString lastSaid(const CommandRunner& run, int count)
    {
        const std::vector<std::string> log = run.recentLog();
        QStringList out;
        for (auto it = log.rbegin(); it != log.rend() && out.size() < count; ++it) {
            const QString l = QString::fromStdString(*it).trimmed();
            if (l.isEmpty() || l.startsWith(QStringLiteral("Command:")) || l.startsWith(QStringLiteral("  ")) || l.endsWith(u':')) continue;
            out.prepend(l);
        }
        return out.join(QStringLiteral(" / "));
    }

    // Only these selected, in this order (what a command working on the selection takes); why not, when one cannot be.
    QString selectOnly(const std::vector<ObjectId>& ids)
    {
        Document& doc = m_host.doc();
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o) return QStringLiteral("no object %1 to select").arg(qint64(id));
            if (const std::string why = notSelectableWhy(doc, *o); !why.empty())
                return QStringLiteral("object %1 cannot be selected: %2").arg(qint64(id)).arg(QString::fromStdString(why));
        }
        doc.setSelection(ids);
        return {};
    }

    int layerIndex(const QString& name, bool make)
    {
        Document& doc = m_host.doc();
        const QString n = name.trimmed();
        if (n.isEmpty()) return -1;
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (QString::fromStdString(layerFullName(doc, i)).compare(n, Qt::CaseInsensitive) == 0) return i;
        const QStringList path = n.split(QStringLiteral("::"), Qt::SkipEmptyParts);
        if (path.size() == 1) {
            std::string why;
            const int found = findLayer(doc, n.toStdString(), &why);
            if (found >= 0 && !n.at(0).isDigit()) return found;
        }
        if (!make) return -1;
        int parent = -1;
        QString full;
        for (const QString& part : path) {
            full = full.isEmpty() ? part : full + QStringLiteral("::") + part;
            int at = -1;
            for (int i = 0; i < int(doc.layers().size()); ++i)
                if (QString::fromStdString(layerFullName(doc, i)).compare(full, Qt::CaseInsensitive) == 0) at = i;
            if (at < 0) {
                Layer l = doc.newLayer();
                l.name = part.toStdString();
                l.parent = parent;
                at = doc.addLayer(l);
            }
            parent = at;
        }
        return parent;
    }

    // What a call made, changed and removed: {made: [ids], changed, removed, id: the first made}. Also the size guard.
    QJSValue result(const Snapshot& before)
    {
        const Document& doc = m_host.doc();
        const Snapshot after = snapshotOf(doc);
        const Diff d = diffOf(before, after);
        for (ObjectId id : d.made)
            if (const Object* o = doc.find(id)) m_points += pointsOf(o->geometry.get());
        int madeInRun = 0;
        for (const auto& [id, st] : after)
            if (!m_start.count(id)) ++madeInRun;
        if (madeInRun > m_opt.maxObjects) {
            sizeStop = true;
            stopped = true;
            stopWhy = QStringLiteral("the script made more than %1 objects (run_code's max_objects)").arg(m_opt.maxObjects);
            return fail(stopWhy);
        }
        if (m_points > m_opt.maxPoints) {
            sizeStop = true;
            stopped = true;
            stopWhy = QStringLiteral("the script made more than %1 control points and mesh vertices in all (the size guard)").arg(m_opt.maxPoints);
            return fail(stopWhy);
        }
        QVariantMap r{{"made", idsJson(d.made).toVariantList()}, {"changed", idsJson(d.changed).toVariantList()}, {"removed", idsJson(d.removed).toVariantList()}};
        if (!d.made.empty()) r[QStringLiteral("id")] = qint64(d.made.front());
        return js(r);
    }
};

namespace {

// The script's line an error came from: the first frame of the script in its stack ("fn@script:12").
int scriptLineOf(const QJSValue& error)
{
    const QString stack = error.property(QStringLiteral("stack")).toString();
    static const QRegularExpression frame(QStringLiteral("dnurbs-script:(\\d+)"));
    auto m = frame.match(stack);
    if (m.hasMatch()) return m.captured(1).toInt();
    if (error.property(QStringLiteral("fileName")).toString().endsWith(QStringLiteral("dnurbs-script")))
        return error.property(QStringLiteral("lineNumber")).toInt();
    return 0;
}

// Card THREE-JS, item 1: the script's body as a function. A body the engine refuses with a SyntaxError is rewritten to
// ES2016 by esbuild and tried again (code/CodeTranspile.h); `how` then holds the rewrite, for the lines of later errors.
// A body wrong in any syntax gives esbuild's own message at the line as written.
struct ScriptFunction {
    QJSValue fn;        // the function, or the error
    Transpiled how;     // how.ok: the function is the rewritten script
    QString fault;      // set when fn is an error: the message
    int line = 0;       // and its line in the script as written
    QString note;       // something to tell (the rewrite, or that esbuild is not there)
};

QString messageOf(const QJSValue& error)
{
    QString fault = error.property(QStringLiteral("message")).toString();
    const QString name = error.property(QStringLiteral("name")).toString();
    if (fault.isEmpty()) fault = error.toString();
    else if (!name.isEmpty() && name != u"Error") fault = name + QStringLiteral(": ") + fault;
    return fault;
}

// The line of the script as written an error came from, whether or not the script was rewritten.
int writtenLineOf(const QJSValue& error, const Transpiled& how)
{
    const int line = scriptLineOf(error);
    return how.ok && line > 0 ? writtenLine(how, line) : line;
}

ScriptFunction scriptFunction(QJSEngine& engine, const QString& body)
{
    static const QString head = QStringLiteral("(function (params) {"), tail = QStringLiteral("\n})");
    ScriptFunction r;
    r.fn = engine.evaluate(head + body + tail, QStringLiteral("dnurbs-script"), 1);
    if (!r.fn.isError()) return r;
    r.fault = messageOf(r.fn);
    r.line = scriptLineOf(r.fn);
    if (r.fn.property(QStringLiteral("name")).toString() != u"SyntaxError") return r;
    Transpiled t = transpileScript(body);
    if (!t.ok) {
        if (t.missing) r.note = t.error;
        else if (t.errorLine > 0) {  // wrong in any syntax: esbuild's message says what is wrong better
            r.fault = QStringLiteral("SyntaxError: ") + t.error;
            r.line = t.errorLine;
        } else r.note = QStringLiteral("newer JavaScript syntax could not be rewritten: ") + t.error;
        return r;
    }
    QJSValue fn = engine.evaluate(head + t.code + tail, QStringLiteral("dnurbs-script"), 1);
    if (fn.isError()) {  // still refused: the first error stands, with what was tried
        r.note = QStringLiteral("rewritten to ES2016 by esbuild, and the engine still refused it: %1").arg(messageOf(fn));
        return r;
    }
    r.note = t.ms > 0 ? QStringLiteral("newer JavaScript syntax: rewritten to ES2016 by esbuild in %1 ms (error lines are the script's own)").arg(t.ms, 0, 'f', 0)
                      : QStringLiteral("newer JavaScript syntax: rewritten to ES2016 by esbuild (error lines are the script's own)");
    r.fn = fn;
    r.how = std::move(t);
    r.fault.clear();
    r.line = 0;
    return r;
}

// The script with what is inside its strings and comments blanked (line breaks kept): a scene's code carried in a string
// for dn.render.scene has its own `import` lines, which are the render window's, not this script's. A template's ${...}
// parts are code and stay.
QString codeOnly(const QString& code)
{
    QString out = code;
    const int n = int(code.size());
    std::vector<int> templates;  // for each open template literal, how deep in braces its ${ was opened
    int depth = 0;
    auto blank = [&](int i) {
        if (out[i] != u'\n') out[i] = u' ';
    };
    int i = 0;
    auto templateText = [&]() {  // from inside a template's text to its end or its next ${
        while (i < n) {
            if (code[i] == u'\\' && i + 1 < n) {
                blank(i), blank(i + 1);
                i += 2;
            } else if (code[i] == u'`') {
                ++i;
                return;
            } else if (code[i] == u'$' && i + 1 < n && code[i + 1] == u'{') {
                templates.push_back(depth++);
                i += 2;
                return;
            } else blank(i++);
        }
    };
    while (i < n) {
        const QChar c = code[i];
        if (c == u'/' && i + 1 < n && code[i + 1] == u'/') {
            while (i < n && code[i] != u'\n') blank(i++);
        } else if (c == u'/' && i + 1 < n && code[i + 1] == u'*') {
            blank(i), blank(i + 1);
            i += 2;
            while (i < n && !(code[i] == u'*' && i + 1 < n && code[i + 1] == u'/')) blank(i++);
            if (i < n) {
                blank(i), blank(i + 1);
                i += 2;
            }
        } else if (c == u'"' || c == u'\'') {
            ++i;
            while (i < n && code[i] != c && code[i] != u'\n') {
                if (code[i] == u'\\' && i + 1 < n) blank(i++);
                blank(i++);
            }
            if (i < n) ++i;
        } else if (c == u'`') {
            ++i;
            templateText();
        } else if (c == u'{') {
            ++depth, ++i;
        } else if (c == u'}') {
            --depth, ++i;
            if (!templates.empty() && templates.back() == depth) {
                templates.pop_back();
                templateText();
            }
        } else ++i;
    }
    return out;
}

// The words a script may not use: module loading reads files.
QString forbiddenWords(const QString& whole)
{
    const QString code = codeOnly(whole);
    static const QRegularExpression importCall(QStringLiteral("(^|[^.\\w$])import\\s*[(\\s{*\"']"));
    if (importCall.match(code).hasMatch()) return QStringLiteral("import is not available in run_code (a script reads no files; everything is in dn; three.js's add-ons: "
                              "dn.three.addon('loaders/SVGLoader'))");
    return {};
}

}  // namespace

RunResult runCode(Host& host, const RunOptions& in)
{
    RunResult res;
    RunOptions opt = in;
    opt.seconds = std::clamp(opt.seconds, 0.1, 120.0);
    res.dryRun = opt.dryRun;
    QElapsedTimer clock;
    clock.start();
    if (const QString w = forbiddenWords(opt.code); !w.isEmpty()) {
        res.error = w;
        return res;
    }
    std::string why;
    if (!host.begin(opt.dryRun, opt.summary.toStdString(), why)) {
        res.error = QString::fromStdString(why);
        return res;
    }
    Document& doc = host.doc();
    // A saved script's last run taken away first (card 37F, parametric scripts).
    if (!opt.replace.empty()) {
        doc.beginUndo("code: replace the last run");
        for (ObjectId id : opt.replace)
            if (doc.find(id)) doc.remove(id);
        doc.endUndo();
    }
    const Snapshot start = snapshotOf(doc);
    const Snapshot original = start;

    QJSEngine engine;  // no extensions: the language and dn only
    CodeApi api(host, engine, opt, start);
    QJSEngine::setObjectOwnership(&api, QJSEngine::CppOwnership);
    engine.globalObject().setProperty(QStringLiteral("__dnHost"), engine.newQObject(&api));
    engine.globalObject().setProperty(QStringLiteral("__dnCreativeHost"), engine.newQObject(&api));  // card 39E

    // The watchdog: the time limit and the memory guard interrupt the engine from here.
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    const double rss0 = residentMb();
    std::thread watchdog([&] {
        std::unique_lock<std::mutex> lock(mu);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(qint64(opt.seconds * 1000));
        while (!done) {
            // Always a real wait (a deadline already passed would not release the lock the run's end needs).
            cv.wait_for(lock, std::chrono::milliseconds(50));
            if (done) break;
            QString stop;
            if (std::chrono::steady_clock::now() >= deadline) stop = QStringLiteral("stopped: the time limit (%1 s) was reached").arg(opt.seconds);
            else if (rss0 > 0 && residentMb() - rss0 > opt.memoryMb)
                stop = QStringLiteral("stopped: Sophicfire's memory grew by more than %1 MB while the script ran (the memory guard)").arg(opt.memoryMb);
            if (!stop.isEmpty() && !api.stopped) {
                api.stopWhy = stop;
                api.stopped = true;
                engine.setInterrupted(true);
            }
        }
    });

    engine.evaluate(QString::fromUtf8(scriptPolyfills()), QStringLiteral("dnurbs-polyfills"), 1);  // card THREE-JS, item 1
    QJSValue prelude = engine.evaluate(QString::fromUtf8(codePrelude()), QStringLiteral("dnurbs-api"), 1);
    if (!prelude.isError()) prelude = engine.evaluate(QString::fromUtf8(creativePrelude()), QStringLiteral("dnurbs-creative"), 1);  // card 39E
    QJSValue value;
    QString fault, syntaxFault;
    int syntaxLine = 0;
    Transpiled how;  // card THREE-JS, item 1: set when the script ran rewritten to ES2016
    if (prelude.isError()) {
        fault = QStringLiteral("the dn library did not load: %1").arg(prelude.toString());
    } else {
        QJSValue params = engine.toScriptValue(opt.params.toVariantMap());
        // The script is the body of a function: `return` gives the answer's value; its line 1 is the program's line 1.
        ScriptFunction script = scriptFunction(engine, creativeWrap(opt.code));
        const QJSValue fn = script.fn;
        how = script.how;
        if (!script.note.isEmpty()) api.notes << script.note;
        if (fn.isError()) {
            value = fn;
            syntaxFault = script.fault;
            syntaxLine = script.line;
        } else {
            value = fn.call({params});
            // Card 39E: the shapes still waiting are made (their ids are then in what the script returned).
            if (!value.isError() && !api.stopped) {
                const QJSValue fin = engine.globalObject().property(QStringLiteral("__dnCreativeFinish")).call();
                if (fin.isError()) value = fin;
            }
        }
        if (value.isError() || api.stopped) {
            if (api.stopped) fault = api.stopWhy;
            else if (!syntaxFault.isEmpty()) {
                fault = syntaxFault;
                res.line = syntaxLine;
            } else {
                fault = messageOf(value);
                res.line = writtenLineOf(value, how);
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(mu);
        done = true;
    }
    cv.notify_all();
    watchdog.join();
    engine.setInterrupted(false);
    // A command left waiting by the script is cancelled (it did not finish).
    if (host.runner().active()) {
        host.runner().input(Input::escape());
        host.settle();
        if (fault.isEmpty()) fault = QStringLiteral("a command was left waiting at the end of the script (it was cancelled)");
    }

    res.printed = api.printed;
    res.calls = api.calls;
    if (api.threeLoadMs > 0) api.notes << QStringLiteral("three.js loaded in %1 ms").arg(api.threeLoadMs, 0, 'f', 0);  // card THREE-JS
    res.notes = api.notes;
    if (fault.isEmpty() && !value.isUndefined()) {
        res.returned = jsonOfJs(value);
        if (!opt.fullReturn && compact(res.returned).size() > 20000) {
            // Card 58H (batch46 line 214): a long answer cut to what fits but still valid JSON of the same kind (it was
            // turned into one long string): an array's first entries, an object's first keys; a note says what was left.
            const int whole = int(compact(res.returned).size());
            if (res.returned.isArray()) {
                const QJsonArray all = res.returned.toArray();
                QJsonArray kept;
                int size = 2;
                for (const QJsonValue& v : all) {
                    const int n = int(compact(v).size()) + 1;
                    if (size + n > 20000) break;
                    kept.append(v), size += n;
                }
                res.returned = kept;
                api.notes << QStringLiteral("the answer was %1 characters: only its first %2 of %3 entries are returned (all of them: "
                                            "return a part, e.g. result.slice(%2), in another run, or fewer fields per entry)")
                                 .arg(whole).arg(kept.size()).arg(all.size());
            } else if (res.returned.isObject()) {
                const QJsonObject all = res.returned.toObject();
                QJsonObject kept;
                QStringList left;
                int size = 2;
                for (auto it = all.begin(); it != all.end(); ++it) {
                    const int n = int(compact(it.value()).size()) + int(it.key().size()) + 4;
                    if (size + n > 20000) left << it.key();
                    else kept.insert(it.key(), it.value()), size += n;
                }
                res.returned = kept;
                api.notes << QStringLiteral("the answer was %1 characters: the keys %2 were left out (return them in another run)")
                                 .arg(whole).arg(left.join(QStringLiteral(", ")).left(400));
            } else {
                res.returned = QJsonValue(res.returned.toString().left(20000));
                api.notes << QStringLiteral("the answer was %1 characters: its first 20000 are returned").arg(whole);
            }
            res.notes = api.notes;
        }
    }
    res.ok = fault.isEmpty();
    // dn.render: the window does these after a run that is kept.
    if (!api.renderRequests.isEmpty()) {
        if (res.ok && !opt.dryRun) res.render = api.renderRequests;
        else if (res.ok) res.notes << QStringLiteral("dry run: the render window was not touched (%1 request%2 would go to it)").arg(api.renderRequests.size()).arg(api.renderRequests.size() == 1 ? "" : "s");
    }
    res.error = fault;

    // What the run did, read before the end (a dry run's model is put back then).
    if (res.ok && !opt.tag.isEmpty()) {
        const Snapshot now = snapshotOf(doc);
        doc.beginUndo("code: tag");
        for (const auto& [id, st] : now)
            if (!start.count(id)) {
                std::vector<std::string> tags = doc.find(id)->tags;
                if (std::find(tags.begin(), tags.end(), opt.tag.toStdString()) == tags.end()) tags.push_back(opt.tag.toStdString());
                doc.setObjectTags(id, tags);
            }
        doc.endUndo();
    }
    {
        // Against the model as it was before the replaced objects went (they show as removed).
        Snapshot before = original;
        const Snapshot now = snapshotOf(doc);
        const Diff d = diffOf(before, now);
        for (ObjectId id : d.made)
            if (const Object* o = doc.find(id)) res.made.append(rowOf(doc, *o));
        for (ObjectId id : d.changed)
            if (const Object* o = doc.find(id)) {
                // A tag put on by the run itself is not a change.
                res.changed.append(rowOf(doc, *o));
            }
        for (ObjectId id : d.removed) res.removed.append(QJsonObject{{"id", qint64(id)}});
        for (ObjectId id : opt.replace) res.removed.append(QJsonObject{{"id", qint64(id)}, {"replaced", true}});
    }
    if (!res.ok) {
        res.made = res.changed = res.removed = QJsonArray();
    }
    const QString note = res.ok ? QString() : QStringLiteral("line %1: %2").arg(res.line).arg(res.error);
    res.undo = QString::fromStdString(host.end(res.ok && !opt.dryRun, note.toStdString()));
    res.seconds = clock.elapsed() / 1000.0;
    return res;
}

QString runResultText(const RunResult& r)
{
    QStringList out;
    auto rowLine = [](const QJsonObject& o) {
        QString l = QStringLiteral("id %1 %2").arg(o.value(QStringLiteral("id")).toInteger()).arg(o.value(QStringLiteral("kind")).toString());
        QStringList size;
        for (const auto& v : o.value(QStringLiteral("size")).toArray()) size << QString::number(v.toDouble(), 'g', 6);
        if (size.size() == 3) l += QLatin1Char(' ') + size.join(QStringLiteral(" x "));
        if (o.contains(QStringLiteral("name"))) l += QStringLiteral(" \"%1\"").arg(o.value(QStringLiteral("name")).toString());
        if (o.contains(QStringLiteral("layer")) && o.value(QStringLiteral("layer")).toString() != u"Default")
            l += QStringLiteral(" layer %1").arg(o.value(QStringLiteral("layer")).toString());
        if (o.value(QStringLiteral("closed")).isBool()) l += o.value(QStringLiteral("closed")).toBool() ? QStringLiteral(", closed") : QStringLiteral(", open");
        if (o.value(QStringLiteral("valid")).isBool() && !o.value(QStringLiteral("valid")).toBool()) l += QStringLiteral(", NOT VALID");
        if (o.value(QStringLiteral("volume")).isDouble()) l += QStringLiteral(", volume %1").arg(o.value(QStringLiteral("volume")).toDouble(), 0, 'g', 7);
        else if (o.value(QStringLiteral("length")).isDouble()) l += QStringLiteral(", length %1").arg(o.value(QStringLiteral("length")).toDouble(), 0, 'g', 7);
        return l;
    };
    if (!r.ok) {
        out << (r.line > 0 ? QStringLiteral("error: line %1: %2").arg(r.line).arg(r.error) : QStringLiteral("error: %1").arg(r.error));
        out << (r.dryRun ? QStringLiteral("Dry run: the model is as it was.")
                         : QStringLiteral("The whole script was taken back: the model is as it was before it (nothing to undo)."));
    } else if (r.dryRun) {
        out << QStringLiteral("dry run: the script works; on the model it would make these changes (the model, the window and the undo "
                              "history are as they were; ids a run makes next are the ones shown):");
    } else if (!r.render.isEmpty() && r.made.isEmpty() && r.changed.isEmpty() && r.removed.isEmpty()) {
        // dn.render only: the undo step named here would be an older one.
        out << QStringLiteral("done: the model is unchanged; what the render window was asked (below) makes undo steps of its own (a scene, a material).");
    } else {
        out << QStringLiteral("done as one undo step (%1): undo once takes the whole script back.")
                   .arg(r.undo.isEmpty() ? QStringLiteral("nothing changed") : r.undo);
        if (!r.render.isEmpty())
            out << QStringLiteral("What the render window was asked (below) came after it and makes undo steps of its own (a scene, a material).");
    }
    if (r.ok) {
        const int limit = 60;
        int n = 0;
        auto rows = [&](const QJsonArray& list, const QString& word) {
            for (const auto& v : list) {
                if (n++ == limit) out << QStringLiteral("... (%1 rows more; dn.objects() or get_scene lists them)").arg(r.made.size() + r.changed.size() + r.removed.size() - limit);
                if (n > limit) continue;
                const QJsonObject o = v.toObject();
                out << word + (word == u"removed: " ? QStringLiteral("id %1%2").arg(o.value(QStringLiteral("id")).toInteger()).arg(o.value(QStringLiteral("replaced")).toBool() ? QStringLiteral(" (the saved script's last run)") : QString())
                                                    : rowLine(o));
            }
        };
        rows(r.made, QStringLiteral("new: "));
        rows(r.changed, QStringLiteral("changed: "));
        rows(r.removed, QStringLiteral("removed: "));
        if (r.made.isEmpty() && r.changed.isEmpty() && r.removed.isEmpty()) out << QStringLiteral("objects: none new, changed or removed");
        out << QStringLiteral("objects: %1 new, %2 changed, %3 removed").arg(r.made.size()).arg(r.changed.size()).arg(r.removed.size());
    }
    if (!r.returned.isUndefined() && !r.returned.isNull()) out << QStringLiteral("returned: ") + compact(r.returned);
    if (!r.printed.isEmpty()) out << QStringLiteral("printed:") << r.printed;
    for (const QString& n : r.notes) out << QStringLiteral("note: ") + n;
    out << QStringLiteral("(%1 dn calls, %2 s)").arg(r.calls).arg(r.seconds, 0, 'f', 2);
    return out.join(QLatin1Char('\n'));
}

// ---- card 40A: a session (the Python script node's dn) ----------------------------------------------------------------
struct CodeSession::Impl {
    Document doc;
    CommandRunner run{doc};
    CommandFilePlayer player{run};
    CoreHost host{doc, run, player};
    RunOptions opt;
    Snapshot start;
    QJSEngine engine;
    std::unique_ptr<CodeApi> api;
    QJSValue caller;
    QString fault;
    bool begun = false;
    std::mutex mu;
    std::condition_variable cv;
    bool done = false, busy = false;
    std::chrono::steady_clock::time_point deadline;
    double rss0 = 0;
    std::thread watchdog;
    Transpiled how;      // card THREE-JS, item 1: the item function is the script rewritten to ES2016 (how.ok)
    QString scriptNote;  // and the note that says so
    QJSValue item, reset;  // card 40A: the JavaScript node's code as a function, and what puts the globals back
};

CodeSession::CodeSession(double seconds, int maxObjects, long long maxPoints) : d(std::make_unique<Impl>())
{
    d->run.onFinished([this](const std::string&) { d->player.commandEnded(true); });
    d->run.onCancelled([this](const std::string&) { d->player.commandEnded(false); });
    d->opt.seconds = std::clamp(seconds, 0.1, 120.0);
    d->opt.summary = QStringLiteral("python dn");
    d->opt.maxObjects = maxObjects;  // the node's own limits (objects, memory) still hold over what it gives out
    d->opt.maxPoints = maxPoints;
    std::string why;
    if (!d->host.begin(false, d->opt.summary.toStdString(), why)) {
        d->fault = QString::fromStdString(why);
        return;
    }
    d->begun = true;
    d->start = snapshotOf(d->doc);
    d->api = std::make_unique<CodeApi>(d->host, d->engine, d->opt, d->start);
    QJSEngine::setObjectOwnership(d->api.get(), QJSEngine::CppOwnership);
    d->engine.globalObject().setProperty(QStringLiteral("__dnHost"), d->engine.newQObject(d->api.get()));
    d->engine.globalObject().setProperty(QStringLiteral("__dnCreativeHost"), d->engine.newQObject(d->api.get()));
    d->engine.evaluate(QString::fromUtf8(scriptPolyfills()), QStringLiteral("dnurbs-polyfills"), 1);  // card THREE-JS, item 1
    QJSValue prelude = d->engine.evaluate(QString::fromUtf8(codePrelude()), QStringLiteral("dnurbs-api"), 1);
    if (!prelude.isError()) prelude = d->engine.evaluate(QString::fromUtf8(creativePrelude()), QStringLiteral("dnurbs-creative"), 1);
    if (prelude.isError()) {
        d->fault = QStringLiteral("the dn library did not load: %1").arg(prelude.toString());
        return;
    }
    // dn.<path> once per list of arguments; the answers as JSON text.
    d->caller = d->engine.evaluate(QStringLiteral(
        "(function (path, text) {\n"
        "  var calls = JSON.parse(text), parts = path.split('.'), owner = dn;\n"
        "  for (var i = 0; i < parts.length - 1; i++) owner = owner === undefined || owner === null ? undefined : owner[parts[i]];\n"
        "  var f = owner === undefined || owner === null ? undefined : owner[parts[parts.length - 1]];\n"
        "  if (typeof f !== 'function') throw new Error('dn has no function ' + path);\n"
        "  var out = [];\n"
        "  for (var k = 0; k < calls.length; k++) { var r = f.apply(owner, calls[k]); out.push(r === undefined ? null : r); }\n"
        "  return JSON.stringify(out);\n"
        "})"), QStringLiteral("dnurbs-python"), 1);
    if (d->caller.isError()) {
        d->fault = d->caller.toString();
        return;
    }
    d->rss0 = residentMb();
    Impl* p = d.get();
    d->watchdog = std::thread([p] {
        std::unique_lock<std::mutex> lock(p->mu);
        while (!p->done) {
            p->cv.wait_for(lock, std::chrono::milliseconds(50));
            if (p->done) break;
            if (!p->busy) continue;
            QString stop;
            if (std::chrono::steady_clock::now() >= p->deadline) stop = QStringLiteral("stopped: the time limit (%1 s) was reached").arg(p->opt.seconds);
            else if (p->rss0 > 0 && residentMb() - p->rss0 > p->opt.memoryMb)
                stop = QStringLiteral("stopped: Sophicfire's memory grew by more than %1 MB while dn ran (the memory guard)").arg(p->opt.memoryMb);
            if (!stop.isEmpty() && !p->api->stopped) {
                p->api->stopWhy = stop;
                p->api->stopped = true;
                p->engine.setInterrupted(true);
            }
        }
    });
}

CodeSession::~CodeSession()
{
    if (d->watchdog.joinable()) {
        {
            std::lock_guard<std::mutex> lock(d->mu);
            d->done = true;
        }
        d->cv.notify_all();
        d->watchdog.join();
    }
    if (d->run.active()) d->run.input(Input::escape());
    if (d->begun) d->host.end(false, std::string());  // nothing kept: what the node gives out is held by the graph
}

bool CodeSession::ready() const { return d->fault.isEmpty(); }
QString CodeSession::error() const { return d->fault; }
Document& CodeSession::doc() { return d->doc; }

bool CodeSession::prepareItems(const QString& body, QString& error)
{
    if (!d->fault.isEmpty()) return error = d->fault, false;
    if (const QString w = forbiddenWords(body); !w.isEmpty()) return error = w, false;
    ScriptFunction script = scriptFunction(d->engine, body);
    d->item = script.fn;
    d->how = script.how;
    d->scriptNote = script.note;
    if (d->item.isError()) {
        const int line = script.line;
        QString msg = script.fault;
        if (!script.note.isEmpty()) msg += QStringLiteral(" (") + script.note + u')';
        error = line > 0 ? QStringLiteral("line %1: %2").arg(line).arg(msg) : msg;
        d->item = QJSValue();
        return false;
    }
    // The globals as they are now: after each item, the ones it added go and the ones it changed come back.
    d->reset = d->engine.evaluate(QStringLiteral(
        "(function () {\n"
        "  var G = (function () { return this; })(), names = Object.getOwnPropertyNames(G), keep = {};\n"
        "  var kept = ['THREE', 'DOMParser', 'TextDecoder', 'TextEncoder'];\n"  // card THREE-JS2: the add-ons' polyfills stay too
        "  names = names.filter(function (n) { return kept.indexOf(n) < 0; });\n"  // card THREE-JS: not read (that loads three.js); kept once loaded
        "  names.forEach(function (n) { keep[n] = G[n]; });\n"
        "  return function () {\n"
        "    Object.getOwnPropertyNames(G).forEach(function (n) {\n"
        "      if (kept.indexOf(n) >= 0) return;\n"
        "      if (!Object.prototype.hasOwnProperty.call(keep, n)) { try { delete G[n]; } catch (e) {} }\n"
        "      else if (G[n] !== keep[n]) { try { G[n] = keep[n]; } catch (e) {} }\n"
        "    });\n"
        "    __dnCreativeReset();\n"
        "  };\n"
        "})()"), QStringLiteral("dnurbs-reset"), 1);
    if (d->reset.isError()) return error = d->reset.toString(), false;
    return true;
}

RunResult CodeSession::runItem(const QJsonObject& params)
{
    RunResult res;
    if (!d->fault.isEmpty() || d->item.isUndefined()) {
        res.error = d->fault.isEmpty() ? QStringLiteral("no code to run") : d->fault;
        return res;
    }
    QElapsedTimer clock;
    clock.start();
    {
        std::lock_guard<std::mutex> lock(d->mu);
        d->deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(qint64(d->opt.seconds * 1000));
        d->busy = true;
        d->api->restartClock();
        d->api->resetPoints();
        d->api->sizeStop = false;
        d->api->printed.clear();
        d->api->notes.clear();
    }
    QJSValue value = d->item.call({d->engine.toScriptValue(params.toVariantMap())});
    if (!value.isError() && !d->api->stopped) {
        const QJSValue fin = d->engine.globalObject().property(QStringLiteral("__dnCreativeFinish")).call();
        if (fin.isError()) value = fin;
    }
    bool stopped = false;
    {
        std::lock_guard<std::mutex> lock(d->mu);
        d->busy = false;
        stopped = d->api->stopped;
    }
    d->engine.setInterrupted(false);
    QString fault;
    if (stopped) fault = d->api->stopWhy;
    else if (value.isError()) {
        fault = value.property(QStringLiteral("message")).toString();
        const QString name = value.property(QStringLiteral("name")).toString();
        if (fault.isEmpty()) fault = value.toString();
        else if (!name.isEmpty() && name != u"Error") fault = name + QStringLiteral(": ") + fault;
        res.line = writtenLineOf(value, d->how);
    }
    if (d->run.active()) {
        d->run.input(Input::escape());
        d->host.settle();
        if (fault.isEmpty()) fault = QStringLiteral("a command was left waiting at the end of the script (it was cancelled)");
    }
    res.printed = d->api->printed;
    res.notes = d->api->notes;
    if (!d->scriptNote.isEmpty()) {  // said once, with the first item
        res.notes.prepend(d->scriptNote);
        d->scriptNote.clear();
    }
    res.calls = d->api->calls;
    if (fault.isEmpty() && !value.isUndefined()) res.returned = jsonOfJs(value);
    res.ok = fault.isEmpty();
    res.error = fault;
    // The next item starts as this one did.
    d->api->stopped = false;
    d->api->stopWhy.clear();
    d->api->sizeStop = false;
    if (d->reset.isCallable()) d->reset.call();
    d->engine.setInterrupted(false);
    res.seconds = clock.elapsed() / 1000.0;
    return res;
}

bool CodeSession::call(const QString& path, const QString& calls, QString& answers, QString& error)
{
    if (!d->fault.isEmpty()) return error = d->fault, false;
    if (d->api->sizeStop) return error = d->api->stopWhy, false;
    {
        std::lock_guard<std::mutex> lock(d->mu);
        d->deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(qint64(d->opt.seconds * 1000));
        d->busy = true;
        d->api->restartClock();
    }
    const QJSValue r = d->caller.call({QJSValue(path), QJSValue(calls)});
    bool stopped = false;
    {
        std::lock_guard<std::mutex> lock(d->mu);
        d->busy = false;
        stopped = d->api->stopped;
    }
    if (d->run.active()) {
        d->run.input(Input::escape());
        d->host.settle();
        if (!r.isError() && !stopped) return error = QStringLiteral("%1: a command was left waiting (it was cancelled)").arg(path), false;
    }
    if (stopped) {
        error = d->api->stopWhy;
        if (!d->api->sizeStop) {  // the time limit or the memory guard: the next call may go on
            d->api->stopped = false;
            d->api->stopWhy.clear();
        }
        d->engine.setInterrupted(false);
        return false;
    }
    if (r.isError()) {
        QString msg = r.property(QStringLiteral("message")).toString();
        const QString name = r.property(QStringLiteral("name")).toString();
        if (msg.isEmpty()) msg = r.toString();
        else if (!name.isEmpty() && name != u"Error") msg = name + QStringLiteral(": ") + msg;
        error = msg;
        return false;
    }
    answers = r.toString();
    return true;
}

}  // namespace dn::code

#include "CodeEngine.moc"

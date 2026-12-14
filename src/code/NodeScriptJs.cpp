// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38A (docs/commands/batch38_nodes_from_gh.md): the JavaScript script node's engine. A node's code runs in run_code's
// sandboxed engine (CodeEngine.h) on a model of its own, made for the run: each geometry input is added to it and comes
// in as {id, kind}, so the code reads it with dn (dn.surfaceAt, dn.closestPoint, dn.isocurve, dn.pointAtLength ...) and
// can make geometry with dn too. The outputs are declared before the code and read back after it. Nothing reaches the
// user's model, files or the network; there is no undo step. The core's script node finds this engine through
// nodes::setJavaScriptRunner, called when DNURBS (or the code tests) starts.
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <cmath>
#include <string>

#include "code/CodeCreative.h"  // card 39E
#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "core/nodes/ScriptNode.h"

namespace dn::code {

namespace {

using nodes::Data;
using nodes::ScriptPort;
using nodes::ScriptResult;
using nodes::Type;
using nodes::Value;

QJsonArray xyz(double x, double y, double z) { return QJsonArray{x, y, z}; }

// One node value as JavaScript sees it; geometry is added to `doc` and given as {id, kind}.
QJsonValue toJs(const Value& v, Document& doc)
{
    if (const double* d = v.asNumber()) return std::isfinite(*d) ? QJsonValue(*d) : QJsonValue();
    if (const long long* i = v.asInteger()) return QJsonValue(qint64(*i));
    if (const bool* b = v.asBoolean()) return QJsonValue(*b);
    if (const std::string* t = v.asText()) return QJsonValue(QString::fromStdString(*t));
    if (const ON_3dPoint* p = v.asPoint()) return xyz(p->x, p->y, p->z);
    if (const ON_3dVector* p = v.asVector()) return xyz(p->x, p->y, p->z);
    if (const ON_Plane* p = v.asPlane())
        return QJsonObject{{"origin", xyz(p->origin.x, p->origin.y, p->origin.z)}, {"x", xyz(p->xaxis.x, p->xaxis.y, p->xaxis.z)},
                           {"y", xyz(p->yaxis.x, p->yaxis.y, p->yaxis.z)}, {"z", xyz(p->zaxis.x, p->zaxis.y, p->zaxis.z)}};
    if (const ON_Color* c = v.asColour()) return QJsonValue(QString::fromStdString(nodes::colourText(*c)));
    if (const Value::Geometry* g = v.asGeometry(); g && *g) {
        const ObjectId id = doc.add(**g, -1, nullptr, true);
        if (!id) return QJsonValue();
        return QJsonObject{{"id", qint64(id)}, {"kind", QString::fromStdString(objectKindName(**g))}};
    }
    return QJsonValue();
}

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    if (!v.isArray()) return std::nullopt;
    const QJsonArray a = v.toArray();
    if (a.size() != 2 && a.size() != 3) return std::nullopt;
    for (const auto& x : a)
        if (!x.isDouble()) return std::nullopt;
    return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() == 3 ? a[2].toDouble() : 0.0);
}

// What the code gave an output, as node values (appended to `out`); geometry ids read from `doc`.
void fromJs(const QJsonValue& v, Type type, const Document& doc, Data& out, std::vector<std::string>& warnings, const std::string& port, int depth = 0)
{
    if (v.isNull() || v.isUndefined()) return;
    if (v.isBool()) out.push_back(Value::boolean(v.toBool()));
    else if (v.isDouble()) {
        const double d = v.toDouble();
        if (type == Type::Integer && std::abs(d - std::round(d)) < 1e-9) out.push_back(Value::integer((long long)std::llround(d)));
        else out.push_back(Value::number(d));
    } else if (v.isString()) out.push_back(Value::text(v.toString().toStdString()));
    else if (v.isArray()) {
        const bool scalar = type == Type::Number || type == Type::Integer || type == Type::Boolean || type == Type::Text;
        if (!scalar && depth == 0)
            if (const auto p = pointOf(v)) {
                out.push_back(type == Type::Vector ? Value::vector(ON_3dVector(*p)) : Value::point(*p));
                return;
            }
        if (!scalar && depth > 0)
            if (const auto p = pointOf(v)) {
                out.push_back(type == Type::Vector ? Value::vector(ON_3dVector(*p)) : Value::point(*p));
                return;
            }
        if (depth > 2) {
            warnings.push_back(port + ": a list inside a list inside a list is left out (outputs are flat lists).");
            return;
        }
        for (const auto& x : v.toArray()) fromJs(x, type, doc, out, warnings, port, depth + 1);
    } else if (v.isObject()) {
        const QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("origin")) && o.contains(QStringLiteral("z"))) {
            const auto origin = pointOf(o.value(QStringLiteral("origin")));
            const auto x = pointOf(o.value(QStringLiteral("x"))), z = pointOf(o.value(QStringLiteral("z")));
            if (origin && z) {
                ON_Plane pl(*origin, ON_3dVector(*z));
                if (x) {
                    const ON_3dVector xa(*x), za(*z);
                    pl = ON_Plane(*origin, xa, ON_CrossProduct(za, xa));
                }
                out.push_back(Value::plane(pl));
                return;
            }
        }
        std::vector<double> ids;
        if (o.value(QStringLiteral("ids")).isArray() && !o.value(QStringLiteral("ids")).toArray().isEmpty())
            for (const auto& x : o.value(QStringLiteral("ids")).toArray()) ids.push_back(x.toDouble());
        else if (o.value(QStringLiteral("id")).isDouble()) ids.push_back(o.value(QStringLiteral("id")).toDouble());
        if (ids.empty()) {
            out.push_back(Value::text(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)).toStdString()));
            return;
        }
        for (double id : ids) {
            const Object* ob = doc.find(ObjectId(id));
            if (!ob || !ob->geometry) {
                warnings.push_back(port + ": there is no object " + std::to_string((long long)id) + " (left out).");
                continue;
            }
            out.push_back(Value::geometry(ob->geometry));
        }
    }
}

// A JavaScript name for a port (the core checks the names; this guards the code it writes).
bool plainName(const std::string& n)
{
    if (n.empty() || std::isdigit((unsigned char)n[0])) return false;
    for (char c : n)
        if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}

// The model a node's code runs on: a document of its own with its runner and player.
struct NodeModel {
    Document doc;
    CommandRunner run{doc};
    CommandFilePlayer player{run};
    CoreHost host{doc, run, player};
    NodeModel()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
};

// The code as run: the inputs declared from params (on the code's first line, so its line numbers stay the code's own),
// the outputs declared, and returned at its end.
QString bodyOf(const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs, const std::vector<ScriptPort>& outputs)
{
    std::string head;
    for (const auto& [port, data] : inputs) {
        if (!plainName(port.name)) continue;
        head += "var " + port.name + " = __in[\"" + port.name + "\"]; ";
    }
    std::string tail = "\nreturn {";
    for (const ScriptPort& p : outputs) {
        if (!plainName(p.name)) continue;
        head += "var " + p.name + " = null; ";
        tail += "\"" + p.name + "\": " + p.name + ", ";
    }
    tail += "};";
    // Card 39E: a sketch that drew shapes and left its first geometry output empty gives them out there.
    for (const ScriptPort& p : outputs)
        if (plainName(p.name) && (p.type == Type::Geometry || p.type == Type::Any)) {
            tail = "\nif (" + p.name + " === null && typeof drawn === 'function') { var __drawn = drawn(); if (__drawn.length) " + p.name + " = __drawn; }" + tail;
            break;
        }
    head = "var __in = JSON.parse(params.__in); " + head;
    return QString::fromStdString(head) + creativeWrap(QString::fromStdString(code)) + QString::fromStdString(tail);  // 39E: setup() / draw()
}

// This item's inputs as the script's params (geometry put into `doc`). As JSON text, parsed by the script: real arrays
// and objects (a list handed over as a Qt list is not an Array).
QJsonObject paramsOf(const std::vector<std::pair<ScriptPort, Data>>& inputs, Document& doc)
{
    QJsonObject params;
    for (const auto& [port, data] : inputs) {
        if (!plainName(port.name)) continue;
        QJsonValue v;
        if (port.list) {
            QJsonArray a;
            for (const Value& x : data) a.append(toJs(x, doc));
            v = a;
        } else if (!data.empty()) v = toJs(data.front(), doc);
        params.insert(QString::fromStdString(port.name), v.isUndefined() ? QJsonValue() : v);
    }
    return QJsonObject{{"__in", QString::fromUtf8(QJsonDocument(params).toJson(QJsonDocument::Compact))}};
}

// What the run gave, as the node's outputs.
ScriptResult resultOf(const RunResult& res, const Document& doc, const std::vector<ScriptPort>& outputs)
{
    ScriptResult r;
    for (const QString& p : res.printed) r.log += p.toStdString() + "\n";
    if (!res.ok) {
        r.error = res.line > 0 ? "line " + std::to_string(res.line) + ": " + res.error.toStdString() : res.error.toStdString();
        return r;
    }
    const QJsonObject back = res.returned.toObject();
    for (const ScriptPort& p : outputs) {
        Data d;
        fromJs(back.value(QString::fromStdString(p.name)), p.type, doc, d, r.warnings, p.name);
        r.outputs[p.name] = std::move(d);
    }
    r.ok = true;
    return r;
}

ScriptResult runOnModel(NodeModel& m, const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs,
                        const std::vector<ScriptPort>& outputs, double timeoutSeconds)
{
    RunOptions o;
    o.params = paramsOf(inputs, m.doc);
    o.code = bodyOf(code, inputs, outputs);
    o.seconds = timeoutSeconds;
    o.summary = QStringLiteral("script node");
    o.fullReturn = true;
    return resultOf(runCode(m.host, o), m.doc, outputs);
}

ScriptResult runNodeScript(const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs,
                           const std::vector<ScriptPort>& outputs, double timeoutSeconds)
{
    NodeModel m;
    return runOnModel(m, code, inputs, outputs, timeoutSeconds);
}

// Card 40A: every item of a node on one model and one engine (made once, with dn loaded once): after each item the
// model is emptied and the engine's globals and drawing state put back, so each item starts as on a run of its own.
std::vector<ScriptResult> runNodeScripts(const std::string& code, const std::vector<std::vector<std::pair<ScriptPort, Data>>>& items,
                                         const std::vector<ScriptPort>& outputs, double timeoutSeconds)
{
    std::vector<ScriptResult> rs;
    if (items.empty()) return rs;
    rs.reserve(items.size());
    CodeSession session(timeoutSeconds, 5000, 4'000'000);  // each item: run_code's own limits
    QString why;
    if (!session.prepareItems(bodyOf(code, items.front(), outputs), why)) {
        rs.resize(items.size());
        for (ScriptResult& r : rs) r.error = why.toStdString();
        return rs;
    }
    Document& doc = session.doc();
    for (const auto& inputs : items) {
        rs.push_back(resultOf(session.runItem(paramsOf(inputs, doc)), doc, outputs));
        std::vector<ObjectId> ids;
        for (const Object& o : doc.objects()) ids.push_back(o.id);
        for (ObjectId id : ids) doc.remove(id);
        doc.clearUndo();
    }
    return rs;
}

// Card 40A: run_code's dn for the Python script node (nodes::DnSession over CodeSession).
class PythonDn : public nodes::DnSession {
public:
    explicit PythonDn(double seconds) : m_session(std::make_unique<CodeSession>(seconds)), m_home(QThread::currentThread()) {}
    ~PythonDn() override
    {
        // Ended on another thread than its own (a stopped run): the engine is handed back to its thread to end there.
        if (QThread::currentThread() != m_home && QCoreApplication::instance()) {
            CodeSession* s = m_session.release();
            QMetaObject::invokeMethod(QCoreApplication::instance(), [s] { delete s; }, Qt::QueuedConnection);
        }
    }
    bool ready() const { return m_session->ready(); }
    bool call(const std::string& path, const std::string& calls, std::string& answers, std::string& error) override
    {
        QString a, e;
        const bool ok = m_session->call(QString::fromStdString(path), QString::fromStdString(calls), a, e);
        answers = a.toStdString();
        error = e.toStdString();
        return ok;
    }
    std::uint64_t add(const Value::Geometry& g) override
    {
        if (!g) return 0;
        return std::uint64_t(m_session->doc().add(*g, -1, nullptr, true));
    }
    Value::Geometry geometry(std::uint64_t id) const override
    {
        const Object* o = m_session->doc().find(ObjectId(id));
        return o ? Value::Geometry(o->geometry) : Value::Geometry();
    }

private:
    std::unique_ptr<CodeSession> m_session;
    QThread* m_home = nullptr;
};

[[maybe_unused]] const bool kJsRunnerHandedIn = [] {
    nodes::setJavaScriptRunner(&runNodeScript);
    nodes::setJavaScriptBatchRunner(&runNodeScripts);  // card 40A
    nodes::setDnSessionMaker([](double seconds) -> std::unique_ptr<nodes::DnSession> {
        auto s = std::make_unique<PythonDn>(seconds);
        if (!s->ready()) return nullptr;
        return s;
    });
    return true;
}();

}  // namespace

}  // namespace dn::code

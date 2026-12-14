// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN (docs/commands/code_generators.md): the script engine RunGenerator uses (core/Generators.h has no Qt). A
// generator's script runs as run_code runs one (code/CodeEngine.h: the sandbox, the time limit, the memory and size
// guards), on a CoreHost over a scratch document of its own: what it makes there is what lands in the model. Every
// command line it plays is checked by the generator guard (domains paused for AI clients, as the window's own runner).
// Card CODEGEN2: the scratch document holds copies of the generator's object inputs under their own ids; the host keeps
// them read only (dn.remove, dn.transform, dn.set refuse them; whatever else changes them fails the run in the core),
// answers dn.check on the scratch model, and refuses dn.intent, dn.nodes and dn.tool, which work on the live model.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <set>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Generators.h"
#include "core/ModelCheck.h"
#include "core/ToolsFiles.h"

namespace dn::code {

namespace {

GeneratorCheck& checkFn()
{
    static GeneratorCheck f;
    return f;
}

QJsonObject jsonOfInfo(const Info& info) { return QJsonDocument::fromJson(QByteArray::fromStdString(info.json())).object(); }

// The check tool's common arguments, read here when the window gave no reader of its own (the core's tests).
QJsonObject plainCheck(const Document& doc, const QJsonObject& req)
{
    CheckRequest q;
    auto ids = [&](const char* key, std::vector<ObjectId>& into) {
        const QJsonValue v = req.value(QLatin1String(key));
        const QJsonArray list = v.isArray() ? v.toArray() : v.isDouble() ? QJsonArray{v} : QJsonArray{};
        for (const auto& x : list) into.push_back(ObjectId(x.toDouble()));
    };
    ids("ids", q.ids);
    if (req.value(QStringLiteral("id")).isDouble()) q.ids.insert(q.ids.begin(), ObjectId(req.value(QStringLiteral("id")).toDouble()));
    ids("against", q.against);
    const QJsonValue checks = req.value(QStringLiteral("checks"));
    for (const auto& c : checks.isArray() ? checks.toArray() : checks.isString() ? QJsonArray{checks} : QJsonArray{})
        for (const QString& part : c.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) q.checks.push_back(part.trimmed().toStdString());
    auto number = [&](const char* key) -> std::optional<double> {
        const QJsonValue v = req.value(QLatin1String(key));
        return v.isDouble() ? std::optional<double>(v.toDouble()) : std::nullopt;
    };
    q.clearance = number("clearance");
    q.minWall = number("min_wall");
    q.tol = number("tol");
    q.maxDeviation = number("max_deviation");
    q.together = req.value(QStringLiteral("together")).toBool();
    const QJsonObject r = jsonOfInfo(runChecks(doc, q));
    if (r.contains(QStringLiteral("error"))) return {{"ok", false}, {"error", r.value(QStringLiteral("error"))}};
    QJsonObject out = r;
    out["ok"] = true;
    return out;
}

// The host a generator's script runs on: the scratch document, its inputs read only.
class GeneratorHost : public CoreHost {
public:
    GeneratorHost(Document& doc, CommandRunner& runner, CommandFilePlayer& player, const std::vector<ObjectId>& inputs)
        : CoreHost(doc, runner, player), m_inputs(inputs.begin(), inputs.end())
    {
    }
    std::string readOnlyWhy(std::uint64_t id) const override
    {
        if (!m_inputs.count(id)) return {};
        return "object " + std::to_string(id) +
               " is an input of this generator: it may be read (dn.get, dn.faces, dn.section, dn.closestPoint, dn.check ...), not changed or deleted "
               "(dn.copy it and change the copy)";
    }
    std::optional<QJsonObject> tool(const QString& name, const QJsonObject& args) override
    {
        (void)args;
        QString why;
        if (name == u"intent")
            why = QStringLiteral("dn.intent is not offered inside a code generator: an intent works on the live model (it places, hangs and names "
                                 "things there), which a generator does not reach; write the command lines the intent would run (dn.command), or "
                                 "run the intent after the generator, outside it");
        else if (name == u"nodes")
            why = QStringLiteral("dn.nodes is not offered inside a code generator: a node graph is kept in the live model and bakes into it on its "
                                 "own; compute in the script instead, or make the graph outside the generator");
        else
            why = QStringLiteral("dn.tool(\"%1\") is not offered inside a code generator (the tools answer for the live model, not the "
                                 "generator's own); read with dn.get, dn.scene, dn.faces, dn.edges, dn.section, dn.closestPoint and dn.check")
                      .arg(name);
        return QJsonObject{{"isError", true}, {"text", QStringLiteral("error: ") + why}};
    }
    std::optional<QJsonObject> request(const QJsonObject& req) override
    {
        if (req.value(QStringLiteral("cmd")).toString() != u"check") return std::nullopt;
        return checkFn() ? checkFn()(doc(), req) : plainCheck(doc(), req);
    }

private:
    std::set<std::uint64_t> m_inputs;
};

gen::ScriptOut runGeneratorScript(Document& scratch, const gen::Generator& g, const json::Value& values, const gen::Guard& guard,
                                  const std::vector<ObjectId>& inputs)
{
    gen::ScriptOut out;
    CommandRunner run(scratch);
    CommandFilePlayer player(run);
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    // A command the guard refuses (a paused domain) fails the whole run with its reason, whether or not the script
    // caught the refusal: nothing lands.
    std::string refused;
    if (guard)
        run.setStartGuard([&](const std::string& name) {
            std::string why = guard(name);
            if (!why.empty() && refused.empty()) refused = why;
            return why;
        });
    GeneratorHost host(scratch, run, player, inputs);
    host.undoPrefix = "Generator: ";
    RunOptions opt;
    opt.code = QString::fromStdString(g.code);
    opt.params = QJsonDocument::fromJson(QByteArray::fromStdString(json::write(values))).object();
    opt.seconds = 60;
    opt.maxObjects = 20000;
    opt.summary = QString::fromStdString(g.name);
    const RunResult r = runCode(host, opt);
    out.ok = r.ok && refused.empty();
    out.error = refused.empty() ? r.error.toStdString() : refused;
    out.line = r.line;
    for (const QString& p : r.printed) out.printed.push_back(p.toStdString());
    if (r.ok && !r.returned.isUndefined() && !r.returned.isNull()) {
        const QJsonValue v = r.returned;
        QString t = v.isString() ? v.toString() : v.isDouble() ? QString::number(v.toDouble()) : v.isBool() ? (v.toBool() ? QStringLiteral("true") : QStringLiteral("false"))
                    : v.isArray()  ? QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact))
                                   : QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        out.printed.push_back("returned " + t.left(400).toStdString());
    }
    return out;
}

[[maybe_unused]] const bool registered = [] {
    gen::setScriptRunner(runGeneratorScript);
    return true;
}();

}  // namespace

void setGeneratorCheck(GeneratorCheck check) { checkFn() = std::move(check); }

}  // namespace dn::code

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): run_code, the window's side (cmd "code"). The script runs here, in DNURBS's
// own process, in a fresh QJSEngine (code/CodeEngine.h) against m_doc, through a host that plays command lines with the
// window's own player (so the window's commands work too), answers dn.intent / dn.nodes / dn.check ... with the MCP
// bridge's own code run in this process (mcpToolsInProcess), and holds the run as a plan labelled "code": one undo step
// "[AI] code: ...", the model put back when the script fails or for a dry run (a run_code inside a plan is part of it).
//   code {action: "run", code, params, dry_run, seconds, max_objects, save_as, script}
//   code {action: "list"}
// Parametric scripts (save_as / script): kept in the model's document text under "DNURBS.code.NAME" ({code, params:
// {name: {value, min, max, step}}}); every object a run leaves is tagged code:NAME, and running it again takes those
// away first (one undo step with the new run), as nodes' bake replaces. The answers are English, for the AI client.
#include "MainWindow.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <cmath>

#include "McpBridge.h"
#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/Generators.h"  // card CODEGEN
#include "core/NamedItems.h"

namespace {

QJsonObject codeFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

const char* const kPrefix = "DNURBS.code.";

// The window's host: the core host's lines and inputs on the window's own runner and player, with the window's events
// let through after each, its plan as the undo step, its tools and requests.
class WindowCodeHost : public dn::code::CoreHost {
public:
    WindowCodeHost(dn::Document& doc, dn::CommandRunner& runner, dn::CommandFilePlayer& player, std::function<QJsonObject(const QJsonObject&)> control,
                   std::function<bool(const std::string&)> fileCommand, std::function<void(const std::string&)> say)
        : CoreHost(doc, runner, player), m_control(std::move(control)), m_fileCommand(std::move(fileCommand)), m_say(std::move(say))
    {
    }
    void settle() override { QApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers); }
    dn::code::Outcome playLine(const std::string& line) override
    {
        // Card CODEGEN: a RunGenerator line held to the tiers run_command's is (a new run needs Full).
        if (m_lineGate)
            if (const std::string why = m_lineGate(line); !why.empty()) return {false, why, {}};
        dn::code::Outcome o = CoreHost::playLine(line);
        settle();
        return o;
    }
    std::function<std::string(const std::string&)> m_lineGate;
    std::string renderWhy() const override { return {}; }  // dn.render: the window does them after the run
    std::optional<QJsonObject> tool(const QString& name, const QJsonObject& args) override
    {
        if (!m_tools) m_tools = mcpToolsInProcess([this](const QJsonObject& q) { return m_control(q); });
        return m_tools(name, args);
    }
    std::optional<QJsonObject> request(const QJsonObject& req) override
    {
        QJsonObject q = req;
        q["via"] = "mcp";
        return m_control(q);
    }
    void say(const std::string& line) override { m_say(line); }
    bool fileCommand(const std::string& name) const override { return m_fileCommand(name); }
    bool begin(bool dry, const std::string& summary, std::string& why) override
    {
        const QJsonObject r = m_control({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 1},
                                         {"summary", QString::fromStdString(summary)}, {"label", "code"}});
        if (!r.value(QStringLiteral("ok")).toBool()) {
            why = r.value(QStringLiteral("error")).toString().toStdString();
            return false;
        }
        m_nested = r.value(QStringLiteral("nested")).toBool();
        return true;
    }
    std::string end(bool keep, const std::string& note) override
    {
        const QJsonObject r = m_control({{"cmd", "plan"}, {"action", "end"}, {"keep", keep}, {"note", QString::fromStdString(note)}});
        if (!keep) return {};
        return m_nested ? std::string("part of the plan's one undo step") : r.value(QStringLiteral("undo")).toString().toStdString();
    }

private:
    std::function<QJsonObject(const QJsonObject&)> m_control;
    std::function<bool(const std::string&)> m_fileCommand;
    std::function<void(const std::string&)> m_say;
    std::function<QJsonObject(const QString&, const QJsonObject&)> m_tools;
    bool m_nested = false;
};

QString compactJson(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }

// A parameter's definition from what save_as was given: a number (or text, true/false) as its value, or {value, min, max, step}.
QJsonObject paramDefinition(const QJsonValue& v)
{
    if (v.isObject() && v.toObject().contains(QStringLiteral("value"))) return v.toObject();
    return QJsonObject{{"value", v}};
}

}  // namespace

namespace {
// Card 58H: the last run_code without save_as (its code and what it made), per window's model.
struct LastRun {
    const void* doc = nullptr;
    QString code;
    std::vector<std::uint64_t> ids;
};
LastRun& lastUntaggedRun()
{
    static LastRun last;
    return last;
}
}  // namespace

QJsonObject MainWindow::mcpCodeRequest(const QJsonObject& req)
{
    auto& texts = m_doc.named().documentText;
    auto savedOf = [&](const QString& name) -> std::optional<QJsonObject> {
        const std::string key = kPrefix + name.toStdString();
        for (const auto& [k, v] : texts)
            if (k == key) return QJsonDocument::fromJson(QByteArray::fromStdString(v)).object();
        return std::nullopt;
    };
    auto save = [&](const QString& name, const QJsonObject& value) {
        const std::string key = kPrefix + name.toStdString(), text = compactJson(value).toStdString();
        for (auto& [k, v] : texts)
            if (k == key) {
                v = text;
                return;
            }
        texts.emplace_back(key, text);
    };
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("run"));
    // Card CODEGEN (MainWindowGenerators.cpp): generator=NAME saves (code given), shows or lists a code generator.
    if (req.contains(QStringLiteral("generator")) && action != u"list") return mcpGeneratorRequest(req);
    if (action == u"list") {
        QStringList lines;
        for (const auto& [k, v] : texts) {
            if (k.rfind(kPrefix, 0) != 0) continue;
            const QString name = QString::fromStdString(k.substr(std::string(kPrefix).size()));
            const QJsonObject s = QJsonDocument::fromJson(QByteArray::fromStdString(v)).object();
            int count = 0;
            for (const dn::Object& o : m_doc.objects())
                if (std::find(o.tags.begin(), o.tags.end(), "code:" + name.toStdString()) != o.tags.end()) ++count;
            lines << QStringLiteral("%1: params %2; its last run left %3 objects (tag code:%1)")
                         .arg(name, compactJson(s.value(QStringLiteral("params")).toObject()))
                         .arg(count);
        }
        return {{"ok", true},
                {"text", (lines.isEmpty() ? QStringLiteral("No saved scripts in this model (run_code save_as=NAME keeps one).")
                                          : QStringLiteral("Saved scripts (run_code script=NAME params={...} runs one again):\n") + lines.join(QLatin1Char('\n'))) +
                             QStringLiteral("\n") + QString::fromStdString(dn::gen::listText(m_doc))}};  // card CODEGEN
    }
    if (action != u"run") return codeFail(QStringLiteral("code: action run or list."));
    if (m_codeRunning) return codeFail(QStringLiteral("A script is already running (one at a time)."));
    if (!m_player) return codeFail(QStringLiteral("No command player."));
    if (mcpPlanActive() && req.contains(QStringLiteral("dry_run")))
        return codeFail(QStringLiteral("run_code in a plan takes no dry_run (the plan's mode says whether it is a preview). Nothing was done."));

    dn::code::RunOptions opt;
    opt.code = req.value(QStringLiteral("code")).toString();
    opt.dryRun = req.value(QStringLiteral("dry_run")).toBool();
    opt.seconds = req.value(QStringLiteral("seconds")).toDouble(30);
    opt.maxObjects = std::clamp(req.value(QStringLiteral("max_objects")).toInt(5000), 1, 50000);
    QJsonObject given = req.value(QStringLiteral("params")).toObject();
    const QString script = req.value(QStringLiteral("script")).toString().trimmed();
    QString saveAs = req.value(QStringLiteral("save_as")).toString().trimmed();
    QJsonObject definitions;  // the parameters as kept: name -> {value, min, max, step}
    QStringList notes;
    if (!script.isEmpty()) {
        const auto saved = savedOf(script);
        if (!saved) {
            // Card 58A (batch46 L04): JavaScript given as script= (the name of a saved script) instead of code=.
            static const QRegularExpression codeLike(QStringLiteral("[;(){}=\\n]|\\bdn\\.|\\breturn\\b"));
            if (opt.code.trimmed().isEmpty() && (script.contains(codeLike) || script.size() > 80))
                return {{"ok", false}, {"failed", true},
                        {"text", QStringLiteral("error: script= is the name of a saved script, and this looks like code: give the JavaScript as code= "
                                                "(script=NAME runs one kept with save_as; run_code list=true lists them). Nothing was done.")}};
            return {{"ok", false}, {"failed", true}, {"text", QStringLiteral("error: no saved script %1 in this model (run_code list=true lists them).").arg(script)}};
        }
        if (!opt.code.trimmed().isEmpty()) {
            notes << QStringLiteral("the saved script's code was replaced by the code given");
        } else {
            opt.code = saved->value(QStringLiteral("code")).toString();
        }
        definitions = saved->value(QStringLiteral("params")).toObject();
        for (auto it = given.begin(); it != given.end(); ++it) {
            if (!definitions.contains(it.key()))
                return {{"ok", false}, {"failed", true},
                        {"text", QStringLiteral("error: script %1 has no parameter %2 (its parameters: %3). Nothing was done.")
                                     .arg(script, it.key(), QStringList(definitions.keys()).join(QStringLiteral(", ")))}};
            QJsonObject d = definitions.value(it.key()).toObject();
            QJsonValue v = it.value().isObject() ? it.value().toObject().value(QStringLiteral("value")) : it.value();
            if (v.isDouble()) {
                double x = v.toDouble();
                if (d.value(QStringLiteral("min")).isDouble() && x < d.value(QStringLiteral("min")).toDouble()) {
                    notes << QStringLiteral("%1 = %2 is below its min: %3 used").arg(it.key()).arg(x).arg(d.value(QStringLiteral("min")).toDouble());
                    x = d.value(QStringLiteral("min")).toDouble();
                }
                if (d.value(QStringLiteral("max")).isDouble() && x > d.value(QStringLiteral("max")).toDouble()) {
                    notes << QStringLiteral("%1 = %2 is above its max: %3 used").arg(it.key()).arg(x).arg(d.value(QStringLiteral("max")).toDouble());
                    x = d.value(QStringLiteral("max")).toDouble();
                }
                v = x;
            }
            d[QStringLiteral("value")] = v;
            definitions[it.key()] = d;
        }
        saveAs = script;
    } else if (!saveAs.isEmpty()) {
        for (auto it = given.begin(); it != given.end(); ++it) definitions[it.key()] = paramDefinition(it.value());
    }
    if (opt.code.trimmed().isEmpty()) return codeFail(QStringLiteral("run_code needs code (or script=NAME)."));
    QJsonObject values;
    if (!saveAs.isEmpty()) {
        for (auto it = definitions.begin(); it != definitions.end(); ++it) values[it.key()] = it.value().toObject().value(QStringLiteral("value"));
        opt.tag = QStringLiteral("code:") + saveAs;
        const std::string tag = opt.tag.toStdString();
        for (const dn::Object& o : m_doc.objects())
            if (std::find(o.tags.begin(), o.tags.end(), tag) != o.tags.end()) opt.replace.push_back(o.id);
        // Card 58H (batch58_scores item 9: 6 columns, then 9, left 15): the same code run first without save_as, then
        // saved with new params, left the first run's untagged objects beside the new ones. Those are replaced too.
        if (script.isEmpty() && opt.replace.empty() && lastUntaggedRun().doc == &m_doc &&
            lastUntaggedRun().code == opt.code.simplified()) {
            int still = 0;
            for (std::uint64_t id : lastUntaggedRun().ids)
                if (m_doc.find(dn::ObjectId(id))) opt.replace.push_back(id), ++still;
            if (still > 0)
                notes << QStringLiteral("the %1 object(s) the same code made in the run before (without save_as) are replaced by this run").arg(still);
        }
    } else {
        values = given;
    }
    opt.params = values;
    // Card THREE-JS2: dn.readText / dn.readBytes read files at Full permission only (the control socket's own clients too).
    opt.readFiles = !m_controlViaMcp || mcpTier() >= 2;
    if (headless() && m_headlessSetup.filesGiven)  // 2026-12-24: as Import: only in the folders it was started with
        opt.readRefused = [this](const QString& path) { return headlessAllows(QStringLiteral("dn.readText"), path, true) ? QString() : headlessReadRefusedText(); };
    if (!opt.readFiles)
        opt.readFilesWhy = QStringLiteral("reading files needs Full permission; Sophicfire gives this MCP client %1 (the user can change it in "
                                          "Sophicfire: Tools > MCP Permissions). Give the file's text in the script instead (a string), or ask the user. "
                                          "Nothing was read.")
                               .arg(mcpTier() == 1 ? QStringLiteral("Modeling") : QStringLiteral("Read Only"));
    QString summary = saveAs.isEmpty() ? opt.code.simplified().left(60) : QStringLiteral("%1 %2").arg(saveAs, compactJson(values));
    opt.summary = summary.left(120);

    say(QStringLiteral("[AI] run_code%1%2").arg(opt.dryRun ? QStringLiteral(" (dry run)") : QString(),  // i18n: as is (the channel's own lines are English)
                                                saveAs.isEmpty() ? QString() : QStringLiteral(" ") + saveAs));
    m_codeRunning = true;
    WindowCodeHost host(
        m_doc, m_runner, *m_player,
        [this](const QJsonObject& q) {
            QJsonObject r = q;
            if (!r.contains(QStringLiteral("via"))) r["via"] = "mcp";
            return handleControl(r);
        },
        [this](const std::string& name) { return isFileCommand(QString::fromStdString(name)); }, [this](const std::string& line) { say(QString::fromStdString(line)); });
    host.m_lineGate = [this](const std::string& line) -> std::string {
        if (!m_controlViaMcp) return {};
        const auto refused = generatorGate({{"cmd", "run"}, {"text", QString::fromStdString(line)}}, QStringLiteral("run"), mcpTier());
        return refused ? refused->value(QStringLiteral("error")).toString().toStdString() : std::string();
    };
    dn::code::RunResult res = dn::code::runCode(host, opt);
    m_codeRunning = false;
    for (const QString& n : notes) res.notes.prepend(n);
    if (!opt.dryRun) {
        // What an untagged run made, for a save_as of the same code next (above).
        LastRun& last = lastUntaggedRun();
        last = {};
        if (res.ok && saveAs.isEmpty()) {
            last.doc = &m_doc;
            last.code = opt.code.simplified();
            for (const auto& v : res.made) last.ids.push_back(std::uint64_t(v.toObject().value(QStringLiteral("id")).toDouble()));
        }
    }
    if (res.ok && !opt.replace.empty() && !opt.dryRun)
        res.notes << QStringLiteral("%1 object(s) of the run before were replaced").arg(int(opt.replace.size()));
    if (res.ok && !opt.dryRun && !saveAs.isEmpty()) {
        save(saveAs, QJsonObject{{"code", opt.code}, {"params", definitions}});
        res.notes << QStringLiteral("saved as script %1 (params %2): run_code script=%1 params={...} runs it again, replacing these objects")
                         .arg(saveAs, compactJson(values));
    }
    // dn.render: the window's part, after the run and its undo step are closed.
    if (!res.render.isEmpty()) res.notes << runScriptRenderRequests(res.render);
    if (!res.ok) say(QStringLiteral("[AI] run_code failed: %1").arg(res.line > 0 ? QStringLiteral("line %1: %2").arg(res.line).arg(res.error) : res.error));  // i18n: as is
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
    QJsonObject out{{"ok", true}, {"failed", !res.ok}, {"text", dn::code::runResultText(res)}, {"made", res.made}, {"changed", res.changed},
                    {"removed", res.removed}, {"calls", res.calls}};
    if (!res.ok) {
        out["error"] = res.error;
        out["line"] = res.line;
    }
    return out;
}

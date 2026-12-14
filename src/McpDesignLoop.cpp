// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 55: MCP's design_loop (McpDesignLoop.h).
#include "McpDesignLoop.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/DesignLoop.h"

namespace dnmcp::designloop {

namespace dl = dn::designloop;

const char* const kInstructions =
    "\n\nTrying a design yourself (batch 55; get_guide topic=design_loop gives the method): design_loop op=sweep builds every "
    "variant of the same calls with values put in (calls=[{\"tool\": \"intent\", \"op\": \"mass\", \"size\": [\"{w}\", \"{d}\"], "
    "\"height\": \"{h}\", \"building\": true}] or commands=[\"Box 0,0,0 {w},{d},0 {h}\"]; params={\"w\": [20, 30, 40], \"h\": {\"from\": "
    "12, \"to\": 36, \"steps\": 3}}), each on a copy of the model that is taken back, measures each (gfa, height, envelope, "
    "compactness, sun, far ..., check:curved, or a number read from a reading tool), ranks them by score=[{\"metric\": \"gfa\", "
    "\"goal\": \"max\", \"weight\": 2}, {\"metric\": \"far\", \"limit\": [null, 3]}] and answers a table and a contact sheet, the "
    "best first. Look at the sheet, not only the scores; op=score re-ranks with other weights, op=sheet redraws. Then op=keep "
    "ids=[...] builds the two or three you choose as design options (one undo step), op=rationale writes why (and why not the "
    "others) into the file and op=report gives the written record. Choose two or three values that matter, a few values each; "
    "sweep again nearer the good ones rather than hundreds at once.";

const char* const kExampleArguments =
    "{\"op\": \"sweep\", \"commands\": [\"Box 0,0,0 {w},{d},0 {h}\"], \"params\": {\"w\": [20, 30, 40], \"d\": [12, 18], \"h\": [24, 36]}, "
    "\"score\": [{\"metric\": \"gfa\", \"goal\": \"max\"}, {\"metric\": \"compactness\", \"goal\": \"min\"}, {\"metric\": \"height\", \"limit\": [null, 30]}]}";
const char* const kExampleNote =
    "Twelve boxes (every combination of three widths, two depths and two heights), each built on a copy of the model and taken "
    "back, measured, ranked by floor area (estimated at 3.2 m a storey: no floors were made) and compactness with a 30 m height "
    "limit (the 36 m ones ranked last), answered as a table and a contact sheet; the model is as it was.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString q(const std::string& s) { return QString::fromStdString(s); }

QString textOf(const QJsonObject& r)
{
    QStringList t;
    for (const auto& v : r.value(QStringLiteral("content")).toArray()) t << v.toObject().value(QStringLiteral("text")).toString();
    return t.join(QLatin1Char('\n'));
}

dn::json::Value toCore(const QJsonValue& v)
{
    if (v.isArray()) return dn::json::parse(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact).toStdString()).value_or(dn::json::Value{});
    if (v.isObject()) return dn::json::parse(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).toStdString()).value_or(dn::json::Value{});
    if (v.isDouble()) return dn::json::Value::number(v.toDouble());
    if (v.isString()) return dn::json::Value::string(v.toString().toStdString());
    if (v.isBool()) return dn::json::Value::boolean(v.toBool());
    return {};
}
QJsonValue fromCore(const dn::json::Value& v)
{
    const QByteArray text = QByteArray::fromStdString(dn::json::write(v));
    const QJsonDocument d = QJsonDocument::fromJson("[" + text + "]");
    return d.array().isEmpty() ? QJsonValue() : d.array().at(0);
}

// A metric read from a reading tool's answer: {"name": "glass", "tool": "read_building", "args": {...}, "find": "glass (\\d+)"}.
struct ToolMetric {
    QString name, tool, find;
    QJsonObject args;
};

struct Sweep {
    QString name, brief;
    QJsonArray calls;  // the template, as plan calls
    std::vector<dl::Param> params;
    std::vector<dl::Result> results;
    std::vector<std::string> metrics;  // measured and shown, in order
    std::vector<ToolMetric> toolMetrics;
    std::vector<dl::ScoreItem> score;
    std::vector<dl::Ranked> ranked;
    int total = 0;  // combinations there were
    double seconds = 0, sheetSeconds = 0, rss = 0;
    bool stopped = false;  // the time limit was reached
    QString draw, sheetPath;
};

std::vector<Sweep>& sweeps()
{
    static std::vector<Sweep> s;
    return s;
}
Sweep* findSweep(const QString& name)
{
    auto& s = sweeps();
    if (name.isEmpty()) return s.empty() ? nullptr : &s.back();
    for (Sweep& x : s)
        if (x.name.compare(name, Qt::CaseInsensitive) == 0) return &x;
    return nullptr;
}

const QStringList& argNames()
{
    static const QStringList a = {
        QStringLiteral("op"),      QStringLiteral("name"),    QStringLiteral("brief"),   QStringLiteral("calls"),   QStringLiteral("commands"),
        QStringLiteral("params"),  QStringLiteral("mode"),    QStringLiteral("count"),   QStringLiteral("seed"),    QStringLiteral("variants"),
        QStringLiteral("max"),     QStringLiteral("seconds"), QStringLiteral("draw"),    QStringLiteral("metrics"), QStringLiteral("score"),
        QStringLiteral("sun"),     QStringLiteral("image"),   QStringLiteral("top"),     QStringLiteral("ids"),     QStringLiteral("view"),
        QStringLiteral("columns"), QStringLiteral("style"),   QStringLiteral("export"),  QStringLiteral("table_export"), QStringLiteral("format"),
        QStringLiteral("group"),   QStringLiteral("chosen"),  QStringLiteral("why"),     QStringLiteral("against"), QStringLiteral("next")};
    return a;
}

QString unknownArgs(const QJsonObject& a)
{
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (!argNames().contains(it.key())) unknown << it.key();
    if (unknown.isEmpty()) return {};
    return QStringLiteral("error: design_loop does not know %1 (its arguments: %2). Nothing was done.").arg(unknown.join(QStringLiteral(", ")), argNames().join(QStringLiteral(", ")));
}

QString timingText(const Sweep& s)
{
    int ok = 0;
    double build = 0, measure = 0;
    for (const dl::Result& r : s.results) {
        build += r.buildSeconds, measure += r.measureSeconds;
        if (r.ok) ++ok;
    }
    const int n = std::max<int>(1, int(s.results.size()));
    QString t = QStringLiteral("%1 of %2 variants built (%3 failed) in %4 s: %5 s a variant to build on a copy and take back, %6 s to measure and draw.")
                    .arg(ok)
                    .arg(s.results.size())
                    .arg(int(s.results.size()) - ok)
                    .arg(s.seconds, 0, 'f', 1)
                    .arg(build / n, 0, 'f', 2)
                    .arg(measure / n, 0, 'f', 2);
    if (s.sheetSeconds > 0) t += QStringLiteral(" The contact sheet %1 s more.").arg(s.sheetSeconds, 0, 'f', 2);
    if (s.rss > 0) t += QStringLiteral(" Sophicfire's memory: %1 MB.").arg(s.rss, 0, 'f', 0);
    return t;
}

QString scoreText(const Sweep& s)
{
    if (s.score.empty()) return QStringLiteral("No score given: in the order built (score=[{\"metric\": ..., \"goal\": \"max\"}] ranks them).");
    QStringList parts;
    for (const auto& it : s.score) parts << q(it.text());
    return QStringLiteral("Scored by: ") + parts.join(QStringLiteral("; ")) + QLatin1Char('.');
}

QString paramsText(const Sweep& s)
{
    QStringList ps;
    for (const dl::Param& p : s.params) {
        QStringList vs;
        for (const dl::Value& v : p.values) vs << q(v.shown());
        ps << (vs.isEmpty() ? q(p.name) : QStringLiteral("%1 = %2").arg(q(p.name), vs.join(QStringLiteral(", "))));
    }
    return ps.join(QStringLiteral("; "));
}

dl::Table tableOf(const Sweep& s) { return dl::table(s.params, s.results, s.ranked, s.metrics); }

// The values a tile's caption names: the variant's values, then the two metrics scoring most.
QString captionOf(const Sweep& s, const dl::Ranked& rk)
{
    const dl::Result& r = s.results[size_t(rk.index)];
    if (!rk.over.empty()) return QStringLiteral("OVER 超限: ") + q(rk.over.front());
    // only the values that vary (a constant one says nothing between tiles), so the caption fits under its tile
    QStringList vals;
    for (const auto& [n, v] : r.variant.values) {
        const auto p = std::find_if(s.params.begin(), s.params.end(), [&](const dl::Param& x) { return x.name == n; });
        if (p == s.params.end() || p->values.size() > 1) vals << q(n + "=" + v.shown());
    }
    QStringList parts{vals.join(QLatin1Char(' '))};
    std::vector<std::string> shown;
    for (const auto& it : s.score)
        if (it.weight > 0 && std::find(shown.begin(), shown.end(), it.metric) == shown.end()) shown.push_back(it.metric);
    if (shown.empty()) shown = s.metrics;
    for (size_t i = 0, n = 0; i < shown.size() && n < 2; ++i) {
        const auto f = r.metrics.find(shown[i]);
        if (f == r.metrics.end()) continue;
        const std::string u = dl::metricUnit(shown[i]);
        parts << q(shown[i] + " " + dl::numberText(f->second) + (u.empty() ? "" : " " + u));
        ++n;
    }
    QString c = parts.join(QStringLiteral(" · "));
    if (c.size() > 46) c = c.left(45) + QChar(0x2026);
    return c;
}

// The contact sheet: `ids` (variant ids) or the first `top` by rank.
QJsonObject drawSheet(const Host& host, Sweep& s, const QJsonObject& a, QString* why)
{
    QJsonArray ids, titles, captions;
    QSet<int> wanted;
    for (const auto& v : a.value(QStringLiteral("ids")).toArray()) wanted.insert(v.toInt());
    const int top = std::clamp(a.value(QStringLiteral("top")).toInt(12), 1, 60);
    for (const dl::Ranked& rk : s.ranked) {
        const dl::Result& r = s.results[size_t(rk.index)];
        if (!r.ok) continue;
        if (!wanted.isEmpty() ? !wanted.contains(r.variant.id) : ids.size() >= top) continue;
        ids.append(r.variant.id);
        titles.append(s.score.empty() ? QStringLiteral("%1  %2").arg(q(dl::variantName(r.variant.id)), q(r.variant.label()).left(28))
                                      : (wanted.isEmpty() ? QString() : QStringLiteral("#%1  ").arg(rk.rank)) +  // the tile number is the rank unless ids= picks
                                            QStringLiteral("%1  %2 分").arg(q(dl::variantName(r.variant.id)), q(dl::numberText(rk.score))));
        captions.append(captionOf(s, rk));
    }
    if (ids.isEmpty()) {
        if (why) *why = QStringLiteral("no built variant to draw");
        return {};
    }
    QJsonObject req{{"cmd", "design_loop"}, {"op", "sheet"},  {"name", s.name},
                    {"ids", ids},         {"titles", titles}, {"captions", captions},
                    {"view", a.value(QStringLiteral("view")).toString(QStringLiteral("axon"))},
                    {"columns", a.value(QStringLiteral("columns")).toInt(0)}};
    if (a.contains(QStringLiteral("style"))) req["style"] = a.value(QStringLiteral("style"));
    if (a.contains(QStringLiteral("export"))) req["export"] = a.value(QStringLiteral("export"));
    const QJsonObject r = host.ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) {
        if (why) *why = r.value(QStringLiteral("error")).toString();
        return {};
    }
    s.sheetSeconds = r.value(QStringLiteral("seconds")).toDouble();
    s.rss = r.value(QStringLiteral("rss_mb")).toDouble();
    if (r.contains(QStringLiteral("exported"))) s.sheetPath = r.value(QStringLiteral("exported")).toString();
    return r;
}

// The answer after a sweep, a new score or a sheet: the head lines, the ranking's reason, the table, the sheet.
QJsonObject answer(const Host& host, Sweep& s, const QJsonObject& a, QStringList head)
{
    const dl::Table t = tableOf(s);
    QString sheetWhy;
    QJsonObject sheet;
    const bool image = a.value(QStringLiteral("image")).toBool(true);
    if (image || a.contains(QStringLiteral("export"))) sheet = drawSheet(host, s, a, &sheetWhy);
    head << timingText(s) << scoreText(s);
    if (!s.score.empty()) head << q(dl::whyFirst(s.results, s.ranked, s.score));
    head << QString();
    const QString format = a.value(QStringLiteral("format")).toString(QStringLiteral("text"));
    head << (format == u"markdown" ? q(dl::tableMarkdown(t)) : format == u"csv" ? q(dl::tableCsv(t)) : q(dl::tableText(t)));
    // the notes, once each
    QStringList notes;
    for (const dl::Result& r : s.results)
        for (const std::string& n : r.notes)
            if (!notes.contains(q(n))) notes << q(n);
    if (!notes.isEmpty()) head << QString() << QStringLiteral("notes:") << notes;
    if (const QString te = a.value(QStringLiteral("table_export")).toString(); !te.isEmpty()) {
        const QString text = te.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive) ? q(dl::tableMarkdown(t)) : q(dl::tableCsv(t));
        const QJsonObject w = host.ask({{"cmd", "design_loop"}, {"op", "write"}, {"export", te}, {"text", text}});
        head << (w.value(QStringLiteral("ok")).toBool() ? QStringLiteral("table written: %1").arg(te)
                                                        : QStringLiteral("note: the table was not written: %1").arg(w.value(QStringLiteral("error")).toString()));
    }
    if (!sheet.isEmpty() && sheet.contains(QStringLiteral("exported"))) head << QStringLiteral("sheet written: %1").arg(sheet.value(QStringLiteral("exported")).toString());
    if (!sheetWhy.isEmpty()) head << QStringLiteral("note: no sheet: %1").arg(sheetWhy);
    if (!sheet.isEmpty() && image)
        head << QStringLiteral("The contact sheet below: the variants by rank (title: rank, variant, score; caption: its values and the "
                               "numbers scoring most). Look at them: a high score that reads badly is worth saying.");
    head << QStringLiteral("Next: design_loop op=keep name=\"%1\" ids=[...] builds the chosen ones as design options; op=score score=[...] "
                           "ranks again without building; op=sheet ids=[...] or top= draws others; a new op=sweep nearer the good ones.")
                .arg(s.name);
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", head.join(QLatin1Char('\n'))}}};
    if (!sheet.isEmpty() && image && sheet.contains(QStringLiteral("png")))
        content.append(QJsonObject{{"type", "image"}, {"data", sheet.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

// The metrics asked for: names (gfa, sun ..., check:NAME) or {"name", "tool", "args", "find"}; false with `why`.
bool readMetrics(const QJsonValue& v, std::vector<std::string>& names, std::vector<ToolMetric>& tools, QString* why)
{
    static const QStringList reading = {QStringLiteral("get_object"),  QStringLiteral("read_building"),    QStringLiteral("relations"),
                                        QStringLiteral("check"),       QStringLiteral("schedule"),         QStringLiteral("view_proportions"),
                                        QStringLiteral("get_scene"),   QStringLiteral("find_objects"),     QStringLiteral("list_faces"),
                                        QStringLiteral("list_edges"),  QStringLiteral("structure"),        QStringLiteral("design_options")};
    if (v.isUndefined() || v.isNull()) return true;
    if (!v.isArray()) return *why = QStringLiteral("metrics is a list: [\"gfa\", \"sun\", \"check:curved\", {\"name\": ..., \"tool\": ..., \"args\": {...}, \"find\": \"regex\"}]."), false;
    for (const auto& x : v.toArray()) {
        if (x.isString()) {
            const QString n = x.toString().trimmed();
            if (!dl::isDocumentMetric(n.toStdString()) && !n.startsWith(QStringLiteral("check:")))
                return *why = QStringLiteral("no metric %1 (%2, check:NAME, or {\"name\", \"tool\", \"args\", \"find\"}).")
                                  .arg(n, q([] {
                                           std::string s;
                                           for (const auto& m : dl::documentMetrics()) s += (s.empty() ? "" : ", ") + m;
                                           return s;
                                       }())),
                       false;
            names.push_back(n.toStdString());
        } else if (x.isObject()) {
            const QJsonObject o = x.toObject();
            ToolMetric t{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("tool")).toString(), o.value(QStringLiteral("find")).toString(),
                         o.value(QStringLiteral("args")).toObject()};
            if (t.name.isEmpty() || t.tool.isEmpty() || t.find.isEmpty())
                return *why = QStringLiteral("a metric from a tool is {\"name\": ..., \"tool\": ..., \"args\": {...}, \"find\": \"a regex whose first group is the number\"}."), false;
            if (!reading.contains(t.tool)) return *why = QStringLiteral("a metric's tool reads: one of %1.").arg(reading.join(QStringLiteral(", "))), false;
            if (!QRegularExpression(t.find).isValid()) return *why = QStringLiteral("metric %1: find is no valid regex.").arg(t.name), false;
            tools.push_back(t);
            names.push_back(t.name.toStdString());
        } else {
            return *why = QStringLiteral("each metric is a name or an object."), false;
        }
    }
    return true;
}

// The ids in a tool metric's args: "$masses" and "$made" put in.
QJsonValue withIds(const QJsonValue& v, const QJsonArray& masses, const QJsonArray& made)
{
    if (v.isString()) {
        if (v.toString() == u"$masses") return masses;
        if (v.toString() == u"$made") return made;
        if (v.toString() == u"$mass") return masses.isEmpty() ? QJsonValue() : masses.at(0);
        return v;
    }
    if (v.isArray()) {
        QJsonArray out;
        for (const auto& x : v.toArray()) out.append(withIds(x, masses, made));
        return out;
    }
    if (v.isObject()) {
        QJsonObject out;
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) out[it.key()] = withIds(it.value(), masses, made);
        return out;
    }
    return v;
}

QJsonObject sweep(const Host& host, const QJsonObject& a)
{
    auto refuse = [](const QString& why) { return textResult(QStringLiteral("error: design_loop op=sweep: %1 Nothing was done.").arg(why), true); };
    // the calls a variant is built with
    QJsonArray calls;
    if (a.value(QStringLiteral("calls")).isArray()) calls = a.value(QStringLiteral("calls")).toArray();
    if (a.value(QStringLiteral("commands")).isArray()) {
        if (!calls.isEmpty()) return refuse(QStringLiteral("give calls or commands, not both."));
        for (const auto& c : a.value(QStringLiteral("commands")).toArray()) {
            if (!c.isString()) return refuse(QStringLiteral("commands is a list of command lines (\"Box 0,0,0 {w},{d},0 {h}\")."));
            calls.append(QJsonObject{{"tool", "run_command"}, {"command", c.toString()}});
        }
    }
    if (calls.isEmpty())
        return refuse(QStringLiteral("give calls (a plan's calls: [{\"tool\": \"run_command\", \"command\": \"Box 0,0,0 {w},{d},0 {h}\"}, ...]) or commands (command lines)."));
    if (calls.size() > 60) return refuse(QStringLiteral("at most 60 calls a variant (%1 given).").arg(calls.size()));
    for (const auto& c : calls) {
        const QString t = c.toObject().value(QStringLiteral("tool")).toString();
        if (t == u"design_loop" || t == u"plan" || t == u"batch") return refuse(QStringLiteral("a variant's calls cannot be %1.").arg(t));
    }
    // the variants
    std::string why;
    Sweep s;
    const QString mode = a.value(QStringLiteral("mode")).toString(QStringLiteral("grid"));
    if (mode != u"list" && !dl::parseParams(toCore(a.value(QStringLiteral("params"))), s.params, &why)) return refuse(q(why) + QLatin1Char('.'));
    const int cap = std::clamp(a.value(QStringLiteral("max")).toInt(24), 1, 60);
    std::vector<dl::Variant> vs;
    const dn::json::Value list = toCore(a.value(QStringLiteral("variants")));
    if (!dl::variants(s.params, mode.toStdString(), a.value(QStringLiteral("count")).toInt(12), unsigned(a.value(QStringLiteral("seed")).toInt(1)), &list, cap, vs,
                      &s.total, &why))
        return refuse(q(why) + QLatin1Char('.'));
    if (mode == u"list")  // the names the variants give, in the order first met, with their values
        for (const dl::Variant& v : vs)
            for (const auto& [k, x] : v.values) {
                auto p = std::find_if(s.params.begin(), s.params.end(), [&](const dl::Param& p) { return p.name == k; });
                if (p == s.params.end()) s.params.push_back({k, {}}), p = s.params.end() - 1;
                if (std::none_of(p->values.begin(), p->values.end(), [&](const dl::Value& y) { return y.shown() == x.shown(); })) p->values.push_back(x);
            }
    // the metrics and the score
    QString mwhy;
    std::vector<std::string> asked;
    if (!readMetrics(a.value(QStringLiteral("metrics")), asked, s.toolMetrics, &mwhy)) return refuse(mwhy);
    if (!dl::parseScore(toCore(a.value(QStringLiteral("score"))), s.score, &why)) return refuse(q(why) + QLatin1Char('.'));
    for (const auto& it : s.score) {
        const QString m = q(it.metric);
        const bool known = dl::isDocumentMetric(it.metric) || m.startsWith(QStringLiteral("check:")) ||
                           std::any_of(s.toolMetrics.begin(), s.toolMetrics.end(), [&](const ToolMetric& t) { return t.name == m; });
        if (!known) return refuse(QStringLiteral("score: no metric %1 (a document metric, check:NAME, or one named in metrics).").arg(m));
    }
    if (asked.empty() && s.score.empty()) asked = {"gfa", "height", "volume"};
    s.metrics = dl::metricsNeeded(asked, s.score);
    dl::SunOptions sunCheck;
    if (!dl::parseSun(toCore(a.value(QStringLiteral("sun"))), sunCheck, &why)) return refuse(q(why) + QLatin1Char('.'));
    QJsonArray docMetrics;
    QStringList checks;
    for (const std::string& m : s.metrics) {
        if (dl::isDocumentMetric(m)) docMetrics.append(q(m));
        else if (q(m).startsWith(QStringLiteral("check:"))) checks << q(m);
    }
    // every variant's calls worked out before anything is built
    const dn::json::Value tmpl = toCore(calls);
    std::vector<QJsonArray> built(vs.size());
    for (size_t i = 0; i < vs.size(); ++i) {
        dn::json::Value out;
        if (!dl::substitute(tmpl, vs[i], out, &why)) return refuse(QStringLiteral("variant %1 (%2): %3.").arg(vs[i].id).arg(q(vs[i].label()), q(why)));
        built[i] = fromCore(out).toArray();
    }
    const QJsonObject state = host.ask({{"cmd", "state"}});
    if (!state.value(QStringLiteral("running")).toString().isEmpty())
        return refuse(QStringLiteral("%1 is waiting for input: finish it or send_input key=Escape first.").arg(state.value(QStringLiteral("running")).toString()));

    s.name = a.value(QStringLiteral("name")).toString().trimmed();
    if (s.name.isEmpty()) {
        int n = int(sweeps().size()) + 1;
        while (findSweep(QStringLiteral("Sweep %1").arg(n))) ++n;
        s.name = QStringLiteral("Sweep %1").arg(n);
    }
    s.brief = a.value(QStringLiteral("brief")).toString();
    s.calls = calls;
    s.draw = a.value(QStringLiteral("draw")).toString(QStringLiteral("masses"));
    if (s.draw != u"building" && s.draw != u"masses") return refuse(QStringLiteral("draw is masses (the masses alone, default: quick and readable) or building (every shown piece: slow, and dense at sheet scale)."));
    const double limit = std::clamp(a.value(QStringLiteral("seconds")).toDouble(300), 5.0, 1800.0);
    host.ask({{"cmd", "design_loop"}, {"op", "begin"}, {"name", s.name}});

    QElapsedTimer whole;
    whole.start();
    for (size_t i = 0; i < vs.size(); ++i) {
        if (whole.elapsed() / 1000.0 > limit) {
            s.stopped = true;
            break;
        }
        dl::Result r;
        r.variant = vs[i];
        QElapsedTimer t;
        t.start();
        double measured = 0;
        bool reached = false;
        const PlanOutcome po = host.plan(built[i], true, QString(), [&](const std::vector<long long>& made, int failedAt) {
            reached = true;
            if (failedAt != 0) return;
            QElapsedTimer mt;
            mt.start();
            QJsonArray ids;
            for (long long id : made) ids.append(id);
            QJsonObject mreq{{"cmd", "design_loop"}, {"op", "measure"}, {"name", s.name}, {"id", vs[i].id}, {"made", ids}, {"draw", s.draw}, {"metrics", docMetrics}};
            if (a.value(QStringLiteral("sun")).isObject()) mreq["sun"] = a.value(QStringLiteral("sun"));
            const QJsonObject m = host.ask(mreq);
            if (!m.value(QStringLiteral("ok")).toBool()) {
                r.notes.push_back(m.value(QStringLiteral("error")).toString().toStdString());
                return;
            }
            const QJsonObject nums = m.value(QStringLiteral("metrics")).toObject();
            for (auto it = nums.begin(); it != nums.end(); ++it) r.metrics[it.key().toStdString()] = it.value().toDouble();
            for (const auto& n : m.value(QStringLiteral("notes")).toArray()) r.notes.push_back(n.toString().toStdString());
            const QJsonArray masses = m.value(QStringLiteral("masses")).toArray();
            // check:NAME: how many of that check's findings failed, on the masses (else what was made)
            for (const QString& c : checks) {
                const QJsonObject cr = host.ask({{"cmd", "check"}, {"checks", QJsonArray{c.mid(6)}}, {"ids", masses.isEmpty() ? ids : masses}});
                if (!cr.value(QStringLiteral("ok")).toBool()) {
                    r.notes.push_back((c + ": " + cr.value(QStringLiteral("error")).toString()).toStdString());
                    continue;
                }
                r.metrics[c.toStdString()] = double(cr.value(QStringLiteral("failed")).toArray().size());
            }
            // a number read from a reading tool's answer
            for (const ToolMetric& tm : s.toolMetrics) {
                const QJsonObject tr = host.call(tm.tool, withIds(tm.args, masses, ids).toObject());
                const QString text = textOf(tr);
                const auto mm = QRegularExpression(tm.find).match(text);
                bool okNum = false;
                const double v = mm.hasMatch() ? QString(mm.lastCapturedIndex() >= 1 ? mm.captured(1) : mm.captured(0)).remove(QLatin1Char(' ')).toDouble(&okNum) : 0;
                if (tr.value(QStringLiteral("isError")).toBool() || !okNum)
                    r.notes.push_back((tm.name + QStringLiteral(": not found in %1's answer (%2)").arg(tm.tool, text.section(QLatin1Char('\n'), 0, 0).left(120))).toStdString());
                else
                    r.metrics[tm.name.toStdString()] = v;
            }
            measured = mt.elapsed() / 1000.0;
        });
        const double all = t.elapsed() / 1000.0;
        if (po.failedAt < 0) return refuse(QStringLiteral("the copy could not be made: %1").arg(po.why.isEmpty() ? po.text.section(QLatin1Char('\n'), 0, 0) : po.why));
        r.ok = po.failedAt == 0 && reached;
        if (!r.ok) r.error = QStringLiteral("call %1: %2").arg(po.failedAt).arg(po.why.isEmpty() ? po.text.section(QLatin1Char('\n'), 0, 0) : po.why).toStdString();
        r.measureSeconds = measured;
        r.buildSeconds = std::max(0.0, all - measured);
        s.results.push_back(std::move(r));
    }
    s.seconds = whole.elapsed() / 1000.0;
    s.ranked = dl::rank(s.results, s.score);

    QStringList head;
    head << QStringLiteral("design_loop sweep \"%1\": %2 of %3 combinations%4; every variant was built on a copy of the model and taken back "
                           "(the model, its undo history and revision are as they were).")
                .arg(s.name)
                .arg(vs.size())
                .arg(s.total)
                .arg(int(vs.size()) < s.total ? QStringLiteral(" (max=%1; mode=random count= draws others)").arg(cap) : QString());
    if (s.stopped) head << QStringLiteral("Stopped at the time limit (seconds=%1): %2 of %3 built.").arg(limit).arg(s.results.size()).arg(vs.size());
    // replaced when one of that name was there
    for (auto it = sweeps().begin(); it != sweeps().end(); ++it)
        if (it->name.compare(s.name, Qt::CaseInsensitive) == 0) {
            sweeps().erase(it);
            break;
        }
    sweeps().push_back(std::move(s));
    return answer(host, sweeps().back(), a, head);
}

// The record of a sweep (55D) as the document keeps it, with the fields given.
QJsonObject recordOf(const Sweep& s)
{
    const dl::Table t = tableOf(s);
    QJsonArray head, rows;
    for (const auto& h : t.head) head.append(q(h));
    for (const auto& r : t.rows) {
        QJsonArray row;
        for (const auto& c : r) row.append(q(c));
        rows.append(row);
    }
    QJsonObject rec{{"name", s.name},
                    {"params", paramsText(s)},
                    {"score", scoreText(s)},
                    {"table", QJsonObject{{"head", head}, {"rows", rows}}},
                    {"time", QDateTime::currentDateTime().toString(Qt::ISODate)}};
    if (!s.brief.isEmpty()) rec["brief"] = s.brief;
    if (!s.score.empty()) rec["first"] = q(dl::whyFirst(s.results, s.ranked, s.score));
    if (!s.sheetPath.isEmpty()) rec["sheet"] = s.sheetPath;
    return rec;
}

const dl::Result* resultOf(const Sweep& s, int id)
{
    for (const dl::Result& r : s.results)
        if (r.variant.id == id) return &r;
    return nullptr;
}
const dl::Ranked* rankOf(const Sweep& s, int id)
{
    for (const dl::Ranked& r : s.ranked)
        if (s.results[size_t(r.index)].variant.id == id) return &r;
    return nullptr;
}

int variantId(const QJsonValue& v)
{
    if (v.isDouble()) return v.toInt();
    QString t = v.toString().trimmed();
    if (t.startsWith(QLatin1Char('V'), Qt::CaseInsensitive)) t = t.mid(1);
    return t.toInt();
}

QJsonObject keep(const Host& host, const QJsonObject& a)
{
    auto refuse = [](const QString& why) { return textResult(QStringLiteral("error: design_loop op=keep: %1 Nothing was done.").arg(why), true); };
    Sweep* s = findSweep(a.value(QStringLiteral("name")).toString());
    if (!s) return refuse(QStringLiteral("no sweep of that name this session (op=list names them; a sweep lasts while the MCP client is connected)."));
    std::vector<int> ids;
    for (const auto& v : a.value(QStringLiteral("ids")).toArray()) {
        const int id = variantId(v);
        const dl::Result* r = resultOf(*s, id);
        if (!r) return refuse(QStringLiteral("sweep %1 has no variant %2.").arg(s->name).arg(v.toVariant().toString()));
        if (!r->ok) return refuse(QStringLiteral("%1 failed to build (%2).").arg(q(dl::variantName(id)), q(r->error)));
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    }
    if (ids.empty()) return refuse(QStringLiteral("ids=[...] the variants to keep (their numbers: V07 is 7)."));
    if (ids.size() > 8) return refuse(QStringLiteral("at most 8 variants kept at once."));
    const QString group = a.value(QStringLiteral("group")).toString(s->name).trimmed();
    QJsonArray names;
    for (int id : ids) names.append(q(dl::variantName(id)));
    // one undo step: a plan of its own, each variant a plan nested in it
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", "run"}, {"steps", int(ids.size())},
                                        {"summary", QStringLiteral("keep %1 of %2").arg(names.size()).arg(s->name)}, {"label", QStringLiteral("design loop keep")}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return refuse(begun.value(QStringLiteral("error")).toString());
    QString error;
    const QJsonObject made = host.call(QStringLiteral("design_options"), {{"op", "create"}, {"group", group}, {"options", names}});
    if (made.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("design_options op=create: %1").arg(textOf(made).section(QLatin1Char('\n'), 0, 0));
    QStringList lines;
    QJsonArray kept;
    const dn::json::Value tmpl = toCore(s->calls);
    for (size_t k = 0; k < ids.size() && error.isEmpty(); ++k) {
        const int id = ids[k];
        const QString opt = q(dl::variantName(id));
        const QJsonObject w = host.call(QStringLiteral("design_options"), {{"op", "work_in"}, {"group", group}, {"option", opt}});
        if (w.value(QStringLiteral("isError")).toBool()) {
            error = QStringLiteral("design_options op=work_in %1: %2").arg(opt, textOf(w).section(QLatin1Char('\n'), 0, 0));
            break;
        }
        const dl::Result* r = resultOf(*s, id);
        dn::json::Value out;
        std::string why;
        if (!dl::substitute(tmpl, r->variant, out, &why)) {
            error = q(why);
            break;
        }
        size_t count = 0;
        const PlanOutcome po = host.plan(fromCore(out).toArray(), false, QStringLiteral("design loop %1").arg(opt),
                                         [&](const std::vector<long long>& m, int) { count = m.size(); });
        if (po.failedAt != 0) {
            error = QStringLiteral("%1 call %2: %3").arg(opt).arg(po.failedAt).arg(po.why);
            break;
        }
        const dl::Ranked* rk = rankOf(*s, id);
        const QString note = QStringLiteral("%1 (%2)%3").arg(q(r->variant.label()), s->name, rk && !s->score.empty() ? QStringLiteral(", rank %1, %2 points").arg(rk->rank).arg(q(dl::numberText(rk->score))) : QString());
        host.ask({{"cmd", "design_loop"}, {"op", "note"}, {"group", group}, {"option", opt}, {"note", note}});
        kept.append(QJsonObject{{"variant", id}, {"group", group}, {"option", opt}});
        lines << QStringLiteral("  %1: %2 objects; note \"%3\"").arg(opt).arg(count).arg(note);
    }
    if (error.isEmpty()) {
        const QJsonObject sw = host.call(QStringLiteral("design_options"), {{"op", "switch"}, {"group", group}, {"option", names.at(0)}});
        if (sw.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("design_options op=switch: %1").arg(textOf(sw).section(QLatin1Char('\n'), 0, 0));
    }
    if (error.isEmpty()) {
        QJsonObject rec = recordOf(*s);
        rec["kept"] = kept;
        const QJsonObject rr = host.ask({{"cmd", "design_loop"}, {"op", "record"}, {"record", rec}});
        if (!rr.value(QStringLiteral("ok")).toBool()) error = QStringLiteral("the record: %1").arg(rr.value(QStringLiteral("error")).toString());
    }
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", error.isEmpty()}, {"steps", int(ids.size())},
                                        {"note", error.isEmpty() ? QString() : QStringLiteral("design loop keep failed: %1").arg(error)}});
    if (!error.isEmpty())
        return textResult(QStringLiteral("error: design_loop op=keep failed: %1\nTaken back: the model is as it was (nothing to undo).").arg(error), true);
    QStringList out;
    out << QStringLiteral("Kept %1 variants of %2 as design options of group %3, built for real with the same calls and values, as one undo step (%4); "
                          "%5 is primary (shown).")
               .arg(ids.size())
               .arg(s->name, group, ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] design loop keep")), names.at(0).toString());
    out << lines;
    out << QStringLiteral("Next: design_options op=table group=\"%1\" compares them with the schedule's numbers, op=image draws them; "
                          "design_loop op=rationale name=\"%2\" chosen= why=\"...\" against={...} next=\"...\" writes why into the file.")
               .arg(group, s->name);
    return textResult(out.join(QLatin1Char('\n')));
}

QJsonObject rationale(const Host& host, const QJsonObject& a)
{
    auto refuse = [](const QString& why) { return textResult(QStringLiteral("error: design_loop op=rationale: %1 Nothing was done.").arg(why), true); };
    const QString name = a.value(QStringLiteral("name")).toString();
    Sweep* s = findSweep(name);
    QJsonObject rec;
    if (s) rec = recordOf(*s);
    else if (!name.isEmpty()) rec["name"] = name;  // a sweep of an earlier session: its record in the file
    else return refuse(QStringLiteral("name= the sweep (op=list names this session's; op=report the file's)."));
    const QString why = a.value(QStringLiteral("why")).toString().trimmed();
    if (!a.contains(QStringLiteral("chosen")) || why.isEmpty())
        return refuse(QStringLiteral("give chosen= (the variant: 7 or \"V07\") and why=\"...\" (what makes it the one, in the brief's terms), and against={\"V03\": \"...\"} for the others."));
    const int chosen = variantId(a.value(QStringLiteral("chosen")));
    if (s && !resultOf(*s, chosen)) return refuse(QStringLiteral("sweep %1 has no variant %2.").arg(s->name).arg(chosen));
    rec["chosen"] = chosen;
    rec["why"] = why;
    if (a.value(QStringLiteral("against")).isObject()) {
        QJsonObject ag;
        const QJsonObject g = a.value(QStringLiteral("against")).toObject();
        for (auto it = g.begin(); it != g.end(); ++it) ag[q(dl::variantName(variantId(it.key())))] = it.value().toString();
        rec["against"] = ag;
    }
    if (a.contains(QStringLiteral("next"))) rec["next"] = a.value(QStringLiteral("next")).toString();
    if (a.contains(QStringLiteral("brief"))) rec["brief"] = a.value(QStringLiteral("brief")).toString();
    // the record and the chosen option's note in one undo step: a plan of their own
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", "run"}, {"steps", 1},
                                        {"summary", QStringLiteral("reasons for %1").arg(rec.value(QStringLiteral("name")).toString())},
                                        {"label", QStringLiteral("design loop rationale")}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return refuse(begun.value(QStringLiteral("error")).toString());
    const QJsonObject r = host.ask({{"cmd", "design_loop"}, {"op", "record"}, {"record", rec}});
    const bool ok = r.value(QStringLiteral("ok")).toBool();
    if (ok) {  // the chosen option's note says so, when it was kept
        const QJsonObject stored = r.value(QStringLiteral("record")).toObject();
        for (const auto& k : stored.value(QStringLiteral("kept")).toArray())
            if (k.toObject().value(QStringLiteral("variant")).toInt() == chosen)
                host.ask({{"cmd", "design_loop"}, {"op", "note"}, {"group", k.toObject().value(QStringLiteral("group"))},
                          {"option", k.toObject().value(QStringLiteral("option"))}, {"note", QStringLiteral("chosen: ") + why.left(200)}});
    }
    host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", ok}, {"steps", 1}, {"note", ok ? QString() : QStringLiteral("design loop rationale failed")}});
    if (!ok) return refuse(r.value(QStringLiteral("error")).toString());
    return textResult(QStringLiteral("The reasons for %1 of %2 are kept in the file (document text %3, one undo step); design_loop op=report name=\"%2\" "
                                     "gives the written record (export= a .md path writes it).")
                          .arg(q(dl::variantName(chosen)), rec.value(QStringLiteral("name")).toString(), QString::fromLatin1(dl::kRecordKey)));
}

QJsonObject report(const Host& host, const QJsonObject& a)
{
    const QJsonObject r = host.ask({{"cmd", "design_loop"}, {"op", "records"}});
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("error: design_loop op=report: %1").arg(r.value(QStringLiteral("error")).toString()), true);
    const QJsonArray recs = r.value(QStringLiteral("records")).toArray();
    const QString name = a.value(QStringLiteral("name")).toString();
    QJsonObject rec;
    for (const auto& v : recs)
        if (name.isEmpty() || v.toObject().value(QStringLiteral("name")).toString().compare(name, Qt::CaseInsensitive) == 0) rec = v.toObject();
    if (rec.isEmpty()) {
        // not recorded yet: this session's sweep, as it stands
        if (Sweep* s = findSweep(name)) rec = recordOf(*s);
        else {
            QStringList names;
            for (const auto& v : recs) names << v.toObject().value(QStringLiteral("name")).toString();
            return textResult(QStringLiteral("error: design_loop op=report: no record %1 in the file%2.")
                                  .arg(name, names.isEmpty() ? QString() : QStringLiteral(" (there are: %1)").arg(names.join(QStringLiteral(", ")))),
                              true);
        }
    }
    const QString md = q(dl::reportMarkdown(toCore(rec)));
    QString tail;
    if (const QString path = a.value(QStringLiteral("export")).toString(); !path.isEmpty()) {
        const QJsonObject w = host.ask({{"cmd", "design_loop"}, {"op", "write"}, {"export", path}, {"text", md}});
        tail = w.value(QStringLiteral("ok")).toBool() ? QStringLiteral("\n(written to %1)").arg(path) : QStringLiteral("\nnote: not written: %1").arg(w.value(QStringLiteral("error")).toString());
    }
    return textResult(md + tail);
}

}  // namespace

QJsonObject tool()
{
    QJsonObject anyList{{"type", "array"}, {"items", QJsonObject{}}};
    QJsonObject callsProp = anyList, commandsProp{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}, variantsProp = anyList, metricsProp = anyList,
                scoreProp = anyList, idsProp = anyList;
    callsProp["description"] = QStringLiteral("sweep: one variant's calls, as plan's calls ([{\"tool\": \"intent\", \"op\": \"mass\", \"size\": [\"{w}\", \"{d}\"], "
                                              "\"height\": \"{h}\", \"building\": true}]); \"{name}\" is the variant's value, \"{w*0.5}\" an expression of the values.");
    commandsProp["description"] = QStringLiteral("sweep: instead of calls, command lines (\"Box 0,0,0 {w},{d},0 {h}\").");
    variantsProp["description"] = QStringLiteral("sweep mode=list: each variant's values, [{\"w\": 20, \"h\": 30}, ...].");
    metricsProp["description"] = QStringLiteral("sweep: what to measure besides the score's: gfa floors footprint far coverage (the schedule of the variant's objects; "
                                                "estimated at 3.2 m a storey when it made no floors) height volume envelope compactness (envelope / volume) masses "
                                                "objects sun sun_ok (winter sun on the facades: mean hours, % with the hours required); \"check:NAME\" (how many of "
                                                "that check's findings fail: check:curved, check:style_fit ...); {\"name\": \"glass\", \"tool\": \"read_building\", "
                                                "\"args\": {...}, \"find\": \"glass (\\\\d+)\"} a number from a reading tool's answer (\"$masses\" in args: the variant's masses).");
    scoreProp["description"] = QStringLiteral("sweep, score: [{\"metric\": \"gfa\", \"goal\": \"max\" | \"min\" | \"target\" (target=) | \"range\" (range=[lo, hi]), "
                                              "\"weight\": 2, \"limit\": [least, most] (null: none; over a limit ranks last)}]; each wish normalised over the variants, 0..100.");
    idsProp["description"] = QStringLiteral("sheet: the variants to draw; keep: the variants to build as design options (7 or \"V07\").");
    return {{"name", "design_loop"},
            {"description",
             QStringLiteral("Try a design yourself: build many variants, measure, rank, look, keep the best with reasons. op=sweep builds every "
                            "variant of calls= (or commands=) with the values of params= put in (\"{w}\"; params={\"w\": [20, 30], \"h\": {\"from\": 12, "
                            "\"to\": 36, \"steps\": 3}}; mode=grid every combination (default), random count= seed=, list variants=[...]; max= at most "
                            "this many, default 24, 60 at most; seconds= a time limit, default 300), each on a copy of the model taken back (a dry-run "
                            "plan: the model, its undo history and revision stay as they were); a variant that fails is noted and the rest go on. It "
                            "measures metrics= and the score's, ranks by score= (wishes with weights, limits), and answers the time it took, why the "
                            "first is first, a table (format=text|markdown|csv; table_export= a .csv or .md path) and a contact sheet (one tile a "
                            "variant by rank, the diagram grammar, one view and scale: top= the first N, default 12; view=axon|plan; draw=masses|building "
                            "at the sweep; export= a .png or .svg path; image=false: none). op=score re-ranks a sweep with another score (nothing "
                            "built); op=sheet draws it again (ids=, top=, view=, columns=, style=, export=). op=keep ids=[...] group= builds those "
                            "variants for real as design options (51C, group default the sweep's name, options V03 ..., the first primary), one undo "
                            "step. op=rationale chosen= why= against={\"V03\": \"...\"} next= brief= writes the reasons into the file (document text "
                            "DNURBS.DesignLoop); op=report the written record (Markdown; export= a .md path). op=list, op=clear. The sweeps last "
                            "while the client is connected; their records in the file. Needs Modeling.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"sweep", "score", "sheet", "keep", "rationale", "report", "list", "clear"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"name", prop("string", QStringLiteral("The sweep's name (default Sweep 1, Sweep 2 ...; the other ops: the last one)."))},
                                      {"brief", prop("string", QStringLiteral("sweep, rationale: the brief in the client's words (kept in the record)."))},
                                      {"calls", callsProp},
                                      {"commands", commandsProp},
                                      {"params", prop("object", QStringLiteral("sweep: each value's name and its values: a list [20, 30, \"flat\"] or a range {\"from\": 10, \"to\": 40, \"steps\": 4} (or \"step\": 10)."))},
                                      {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"grid", "random", "list"}}, {"description", "sweep: every combination (default), random count= of them, or the variants= given."}}},
                                      {"count", prop("integer", QStringLiteral("sweep mode=random: how many (default 12)."))},
                                      {"seed", prop("integer", QStringLiteral("sweep mode=random: the seed (default 1)."))},
                                      {"variants", variantsProp},
                                      {"max", prop("integer", QStringLiteral("sweep: at most this many variants (default 24, at most 60)."))},
                                      {"seconds", prop("number", QStringLiteral("sweep: stop starting variants after this long (default 300)."))},
                                      {"draw", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"masses", "building"}}, {"description", "sweep: a tile shows the variant's masses (default; a variant without one shows what it made) or every shown piece of it (building: slow, dense at sheet scale)."}}},
                                      {"metrics", metricsProp},
                                      {"score", scoreProp},
                                      {"sun", prop("object", QStringLiteral("sweep: the winter sun for sun and sun_ok: latitude, longitude, time_zone, month, day, start, end (true solar hours), required (hours), patch (m); default Shanghai, 20 January, 8-16 h, 2 h, 3 m."))},
                                      {"image", prop("boolean", QStringLiteral("sweep, score, sheet: answer the contact sheet (default true)."))},
                                      {"top", prop("integer", QStringLiteral("sweep, score, sheet: the sheet draws the first N by rank (default 12)."))},
                                      {"ids", idsProp},
                                      {"view", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"axon", "plan"}}, {"description", "The sheet's view (default axon)."}}},
                                      {"columns", prop("integer", QStringLiteral("The sheet's columns (default about square)."))},
                                      {"style", prop("string", QStringLiteral("The sheet's diagram style (default the house style)."))},
                                      {"export", prop("string", QStringLiteral("sweep, score, sheet: the sheet written to this full path (.png or .svg); report: the record to this .md path."))},
                                      {"table_export", prop("string", QStringLiteral("sweep, score, sheet: the table written to this full path (.csv, or .md for Markdown)."))},
                                      {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"text", "markdown", "csv"}}, {"description", "The table in the answer (default text)."}}},
                                      {"group", prop("string", QStringLiteral("keep: the design option group (default the sweep's name)."))},
                                      {"chosen", QJsonObject{{"description", QStringLiteral("rationale: the variant chosen (7 or \"V07\").")}}},
                                      {"why", prop("string", QStringLiteral("rationale: why it is the one, in the brief's terms."))},
                                      {"against", prop("object", QStringLiteral("rationale: why not the others: {\"V03\": \"...\", \"V11\": \"...\"}."))},
                                      {"next", prop("string", QStringLiteral("rationale: what to do next with it."))}}}}}};
}

std::optional<QJsonObject> call(const Host& host, const QString& name, const QJsonObject& a)
{
    if (name != u"design_loop") return std::nullopt;
    if (const QString why = unknownArgs(a); !why.isEmpty()) return textResult(why, true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"sweep") return sweep(host, a);
    if (op == u"keep") return keep(host, a);
    if (op == u"rationale") return rationale(host, a);
    if (op == u"report") return report(host, a);
    if (op == u"score" || op == u"sheet") {
        Sweep* s = findSweep(a.value(QStringLiteral("name")).toString());
        if (!s) return textResult(QStringLiteral("error: design_loop op=%1: no sweep of that name this session (op=list names them).").arg(op), true);
        if (op == u"score") {
            std::string why;
            std::vector<dl::ScoreItem> items;
            if (!dl::parseScore(toCore(a.value(QStringLiteral("score"))), items, &why)) return textResult(QStringLiteral("error: design_loop op=score: %1.").arg(q(why)), true);
            for (const auto& it : items)
                if (std::find(s->metrics.begin(), s->metrics.end(), it.metric) == s->metrics.end())
                    return textResult(QStringLiteral("error: design_loop op=score: %1 was not measured in %2 (it measured %3): sweep again with it in metrics=.")
                                          .arg(q(it.metric), s->name, q([&] {
                                                   std::string t;
                                                   for (const auto& m : s->metrics) t += (t.empty() ? "" : ", ") + m;
                                                   return t;
                                               }())),
                                      true);
            s->score = items;
            s->ranked = dl::rank(s->results, s->score);
            return answer(host, *s, a, {QStringLiteral("design_loop sweep \"%1\" ranked again (nothing built).").arg(s->name)});
        }
        return answer(host, *s, a, {QStringLiteral("design_loop sweep \"%1\" drawn again (nothing built).").arg(s->name)});
    }
    if (op == u"list") {
        if (sweeps().empty()) return textResult(QStringLiteral("No sweeps this session (design_loop op=sweep makes one; op=report reads the records in the file)."));
        if (a.contains(QStringLiteral("name"))) {
            Sweep* s = findSweep(a.value(QStringLiteral("name")).toString());
            if (!s) return textResult(QStringLiteral("error: no sweep %1 (op=list names them).").arg(a.value(QStringLiteral("name")).toString()), true);
            QJsonObject b = a;
            b["image"] = false;
            return answer(host, *s, b, {QStringLiteral("sweep \"%1\": %2").arg(s->name, paramsText(*s))});
        }
        QStringList out{QStringLiteral("%1 sweeps this session:").arg(sweeps().size())};
        for (const Sweep& s : sweeps())
            out << QStringLiteral("  %1: %2 variants of %3 combinations (%4), %5 s").arg(s.name).arg(s.results.size()).arg(s.total).arg(paramsText(s)).arg(s.seconds, 0, 'f', 1);
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (op == u"clear") {
        const QString n = a.value(QStringLiteral("name")).toString();
        if (n.isEmpty()) sweeps().clear();
        else if (Sweep* s = findSweep(n)) sweeps().erase(sweeps().begin() + (s - sweeps().data()));
        host.ask({{"cmd", "design_loop"}, {"op", "clear"}, {"name", n}});
        return textResult(n.isEmpty() ? QStringLiteral("Every sweep forgotten (the records in the file stay).") : QStringLiteral("Sweep %1 forgotten.").arg(n));
    }
    return textResult(QStringLiteral("error: design_loop op is sweep, score, sheet, keep, rationale, report, list or clear. Nothing was done."), true);
}

}  // namespace dnmcp::designloop

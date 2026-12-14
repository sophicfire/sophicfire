// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74D: intent op=design (McpIntentDesign.h).
#include "McpIntentDesign.h"

#include <algorithm>

#include <QRegularExpression>
#include <QSet>

#include "core/arch/ArchStyle.h"
#include "core/arch/Bridge.h"  // card 74C9
#include "core/arch/DesignFlow.h"
#include "core/arch/RepeatUnit.h"  // card 74C3

namespace dnmcp::design {

namespace {

namespace df = dn::arch::design_flow;

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString q(const std::string& s) { return QString::fromStdString(s); }

const QStringList& args()
{
    static const QStringList a = {QStringLiteral("say"),      QStringLiteral("style"),  QStringLiteral("moves"),   QStringLiteral("count"),
                                  QStringLiteral("seed"),     QStringLiteral("typology"), QStringLiteral("site"),  QStringLiteral("climate"),
                                  QStringLiteral("size"),     QStringLiteral("height"), QStringLiteral("storeys"), QStringLiteral("at"),
                                  QStringLiteral("host")};
    return a;
}

QString textOf(const QJsonObject& r)
{
    QStringList t;
    for (const auto& v : r.value(QStringLiteral("content")).toArray()) t << v.toObject().value(QStringLiteral("text")).toString();
    return t.join(QLatin1Char('\n'));
}

std::vector<std::string> wordsOf(const QJsonValue& v)
{
    std::vector<std::string> out;
    auto add = [&](const QString& s) {
        for (const QString& w : s.split(QRegularExpression(QStringLiteral("[\\s,;/]+")), Qt::SkipEmptyParts)) out.push_back(w.toLower().toStdString());
    };
    if (v.isArray())
        for (const auto& x : v.toArray()) add(x.toString());
    else if (v.isString()) add(v.toString());
    return out;
}

// Metres a model unit.
double metresPerUnit(const QString& units)
{
    if (units == u"millimeters") return 0.001;
    if (units == u"centimeters") return 0.01;
    if (units == u"inches") return 0.0254;
    if (units == u"feet") return 0.3048;
    return 1;  // meters, none
}

QString n(double v) { return QString::number(v, 'g', 8); }

// The lines of apply_move's answer worth repeating: what is missing (partial) and the values drawn (the checks are
// given once, at the end, from the last answer: they hold every move's).
QStringList keyLines(const QString& answer)
{
    QStringList out;
    bool inValues = false;
    for (const QString& l : answer.split(QLatin1Char('\n'))) {
        if (l.startsWith(QStringLiteral("Values drawn"))) {
            inValues = true;
            if (l.startsWith(QStringLiteral("Values drawn for"))) out << QStringLiteral("    ") + l;  // card 74I: a move laid under
        }
        else if (l.startsWith(QStringLiteral("Partial:"))) out << QStringLiteral("    ") + l;
        else if (!l.startsWith(QStringLiteral("- "))) inValues = false;
        else if (inValues && out.size() < 40) out << QStringLiteral("    ") + l;
    }
    return out;
}

}  // namespace

const char* const kInstructions =
    "\n\nA vague brief to a designed building (card 74D): intent op=design say=\"河边的小民宿\" (\"70 年代板楼改造\", \"a bus stop "
    "in a small town\") reads the type, scale, site and climate (says what it assumed), takes a base style (style=, or the one "
    "the words name, else a quiet one), chooses two or three signature design moves (find_moves: no conflicts, one a slot, "
    "why each), makes a mass for the programme (size= height= in model units, or host= a mass) and runs each move on it "
    "with apply_move (values sized to the mass, seed=), one undo step; it answers the checks of every move and other move "
    "sets to build as design options. get_guide topic=design_moves gives the whole flow step by step.";

QStringList opNames() { return {QStringLiteral("design")}; }

QJsonObject intentProperties()
{
    QJsonObject strings{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}};
    strings["description"] = QStringLiteral("design: design moves by id, used as they are (find_moves finds them); default chosen from say=.");
    return QJsonObject{
        {"moves", strings},
        {"count", prop("integer", QStringLiteral("design: how many signature moves to choose (1-3, default 2)."))},
        {"seed", prop("integer", QStringLiteral("design: the seed the moves' values are drawn with (default 1); another seed, another variation."))},
        {"typology", prop("string", QStringLiteral("design: the building type (slab point tower house low long cluster pavilion courtyard public); default read from say=."))},
        {"site", prop("string", QStringLiteral("design: the site (urban street slope riverside forest desert coast plot campus village); default read from say=."))},
        {"climate", prop("string", QStringLiteral("design: the climate (temperate hot hot-humid hot-dry cold); default read from say=."))},
    };
}

QJsonArray opsDescribed()
{
    const QJsonObject example{{"op", "design"}, {"say", "a bus stop in a small town"}};
    return {QJsonObject{{"op", "design"},
                        {"arguments", QJsonArray::fromStringList(args())},
                        {"what", QStringLiteral("A vague brief made into a building with design intent, the design flow's steps 1-4 in one call: the type, "
                                                "scale, site and climate read (what was assumed said), a base style, two or three signature design moves "
                                                "(no conflicts, one a slot, why each), a mass for the programme (size= [w, d] and height= in model units, "
                                                "storeys=, at= its corner; or host= a mass) and each move run on it with apply_move (sized to the mass, "
                                                "seed=), one undo step. Answers what was read, the moves with why and their values, every move's checks on "
                                                "the final building, and the other move sets (moves=[...]) to build as design options. Chinese or English.")},
                        {"example", QJsonObject{{"arguments", example},
                                                {"what_it_does", QStringLiteral("A bus shelter 7 x 2.4 m, 2.8 m high (assumed, said), its canopy sized to it on slim "
                                                                                "columns and a second move from another slot, both checked; the answer lists the "
                                                                                "other move sets to try.")}}}}};
}

QString argumentsError(const QJsonObject& a)
{
    if (a.value(QStringLiteral("op")).toString() != u"design") return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(a.value(QStringLiteral("op")).toString());
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !args().contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=design does not know %1 (its arguments: %2, dry_run). Nothing was done.")
            .arg(unknown.join(QStringLiteral(", ")), args().join(QStringLiteral(", ")));
    if (a.value(QStringLiteral("say")).toString().trimmed().isEmpty() && a.value(QStringLiteral("moves")).toArray().isEmpty())
        return QStringLiteral("error: intent op=design needs say=\"<the brief in the client's words>\" (or moves=[...]). Nothing was done.");
    if (a.contains(QStringLiteral("size")) && a.value(QStringLiteral("size")).toArray().size() != 2)
        return QStringLiteral("error: intent op=design size= is [width, depth] in model units. Nothing was done.");
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    const double mpu = metresPerUnit(host.ask({{"cmd", "state"}}).value(QStringLiteral("units")).toString());
    const double upm = 1.0 / mpu;  // model units a metre

    // 1-3: read, style, moves (nothing in the model yet)
    df::Given g;
    g.say = a.value(QStringLiteral("say")).toString().trimmed().toStdString();
    g.style = a.value(QStringLiteral("style")).toString().trimmed().toStdString();
    g.moves = wordsOf(a.value(QStringLiteral("moves")));
    g.typology = wordsOf(a.value(QStringLiteral("typology")));
    g.site = wordsOf(a.value(QStringLiteral("site")));
    g.climate = wordsOf(a.value(QStringLiteral("climate")));
    g.count = a.value(QStringLiteral("count")).toInt(2);
    g.storeys = a.value(QStringLiteral("storeys")).toInt(0);
    g.height = a.value(QStringLiteral("height")).toDouble(0) * mpu;
    if (const QJsonArray s = a.value(QStringLiteral("size")).toArray(); s.size() == 2) g.width = s.at(0).toDouble() * mpu, g.depth = s.at(1).toDouble() * mpu;
    const int seed = a.value(QStringLiteral("seed")).toInt(1);
    df::Brief b = df::read(g);
    // Card 74C9: a footbridge is made by the bridge move (core/arch/Bridge.h) on a mass the span long and the deck wide,
    // its shape, girders, supports and accent read from the words (the seed picks an accent when they name none).
    const bool bridge = std::find(b.typology.begin(), b.typology.end(), "bridge") != b.typology.end();
    std::string bridgeParams;
    if (bridge) {
        std::vector<std::string> heard;
        bridgeParams = dn::arch::bridge::paramsFromWords(g.say, seed, &heard);
        b.what = "a footbridge (a deck between side girders that are its parapets: the bridge move)";
        b.typologyLed = false;
        // the flow's programme still says a footbridge is built as a covered span; it is the bridge move now
        for (std::string& h : b.heard)
            if (h.find("no bridge moves in the library") != std::string::npos) h = "a footbridge -> typology bridge (the bridge move)";
        for (const std::string& h : heard) b.heard.push_back(h);
    }
    // Card 74C3: words that say one unit repeated ("散落的小屋", "顺坡一间间降下去", "a row of shelters along the road",
    // "classrooms around a yard"): the mass is the unit (its size when the words name one and size= is not given), tagged
    // with the arrangement; Building Rules makes the units.
    namespace rp = dn::arch::repeat;
    rp::Heard rep = b.existing || bridge ? rp::Heard() : rp::heard(g.say);
    if (rep.on) {
        rep.spec.seed = a.value(QStringLiteral("seed")).toInt(1);
        for (const std::string& w : rep.words) b.heard.push_back(w);
        if (g.width <= 0 && rep.width > 0) {
            b.width = rep.width, b.depth = rep.depth;
            if (g.height <= 0 && g.storeys <= 0) b.height = rep.height, b.storeys = 1;
            b.assumed.push_back("the unit " + rep.unit + " " + n(rep.width).toStdString() + " x " + n(rep.depth).toStdString() + " m, " + n(b.height).toStdString() +
                                " m high, repeated (" + rep.spec.arrange + ")");
        }
    }
    df::StyleChoice sc = df::chooseStyle(g, b);
    {
        dn::json::Value probe;
        std::string why;
        if (!dn::arch::style::resolve(sc.id, probe, why))
            return textResult(QStringLiteral("error: intent op=design: style %1: %2 (find_styles finds styles). Nothing was done.").arg(q(sc.id), q(why)), true);
    }
    df::Choice ch;
    if (bridge) ch.note = "a footbridge: the bridge move makes it (ArchMove Move=bridge; describe_style name=moves); the library's bridge entries "
                          "(side-girder-parapets, ribbon-path) are drafts waiting for it";
    else ch = df::chooseMoves(g, b, sc.id, seed);
    if (!bridge && ch.why.empty()) df::styleForMoves(g, b, sc, ch, seed);  // card 74J: a style that hides the signature gives way
    if (!ch.why.empty()) return textResult(QStringLiteral("error: intent op=design: %1. Nothing was done.").arg(q(ch.why)), true);

    // 4: the mass and the moves, one undo step
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 0},
                                        {"summary", QString()}, {"label", QStringLiteral("intent design")}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    QString error, massLine;
    qint64 mass = 0, newMass = 0;  // card 74C1: the new part's mass (an existing building's)
    if (a.value(QStringLiteral("host")).isDouble()) {
        mass = a.value(QStringLiteral("host")).toInteger();
        massLine = QStringLiteral("on mass %1 (given; the brief's size not used)").arg(mass);
    } else {
        double x = 0, y = 0;
        if (const QJsonArray at = a.value(QStringLiteral("at")).toArray(); at.size() >= 2) x = at.at(0).toDouble(), y = at.at(1).toDouble();
        const double W = b.width * upm, D = b.depth * upm, H = b.height * upm;
        const QString line = QStringLiteral("Box %1,%2,0 %3,%4,0 %5").arg(n(x), n(y), n(x + W), n(y + D), n(H));
        const QJsonObject r = host.call(QStringLiteral("run_command"), {{"command", line}});
        const QString t = textOf(r);
        static const QRegularExpression newRe(QStringLiteral("(?:^|\\n)new: id (\\d+)"));
        if (auto m = newRe.match(t); m.hasMatch()) mass = m.captured(1).toLongLong();
        if (r.value(QStringLiteral("isError")).toBool() || !mass) error = QStringLiteral("the mass could not be made (%1)").arg(t.section(QLatin1Char('\n'), 0, 0));
        massLine = QStringLiteral("mass %1: run_command \"%2\"").arg(mass).arg(line);
        // Card 74C3: the unit repeated: the tag on the mass says how (Building Rules makes the units from it).
        if (rep.on && mass && error.isEmpty()) {
            const QString tag = q(rp::tagOf(rep.spec));
            const QJsonObject t1 = host.call(QStringLiteral("name_object"), {{"id", mass}, {"name", QStringLiteral("Unit")}, {"add_tags", QJsonArray{tag}}});
            if (t1.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("the unit's mass could not be tagged (%1)").arg(textOf(t1).section(QLatin1Char('\n'), 0, 0));
            massLine += QStringLiteral("\nrepeat_unit: mass %1 is %2, tagged %3 (describe_style name=repeat; another seed=, another arrangement)")
                            .arg(mass)
                            .arg(q(rep.unit.empty() ? std::string("the unit") : rep.unit), tag);
        }
        // Card 74C1: an existing building in the words: this mass tagged existing, the new part made by the relation
        // (stack: storeys on top; front_back: a wing beside it; wrap: a frame round one end), the relation said on it.
        if (b.existing && mass && error.isEmpty()) {
            QJsonArray tags{QStringLiteral("existing"), QStringLiteral("relation:") + q(b.relation)};
            const QJsonObject t1 = host.call(QStringLiteral("name_object"), {{"id", mass}, {"name", QStringLiteral("Existing building")}, {"add_tags", tags}});
            if (t1.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("the existing mass could not be tagged (%1)").arg(textOf(t1).section(QLatin1Char('\n'), 0, 0));
            QString newLine;
            const double sh = b.storeyHeight * upm;
            if (b.relation == "stack") newLine = QStringLiteral("Box %1,%2,%3 %4,%5,%3 %6").arg(n(x), n(y), n(H), n(x + W), n(y + D), n(std::max(1, b.newStoreys) * sh));
            else if (b.relation == "front_back") newLine = QStringLiteral("Box %1,%2,0 %3,%4,0 %5").arg(n(x + W), n(y), n(x + W + std::max(8 * upm, 0.45 * W)), n(y + D), n(H));
            else if (b.relation == "wrap")
                newLine = QStringLiteral("Box %1,%2,0 %3,%4,0 %5").arg(n(x - 1.2 * upm), n(y - 1.2 * upm), n(x + std::max(8 * upm, 0.35 * W)), n(y + D + 1.2 * upm), n(H + sh));
            if (!newLine.isEmpty() && error.isEmpty()) {
                const QJsonObject r2 = host.call(QStringLiteral("run_command"), {{"command", newLine}});
                const QString t2 = textOf(r2);
                qint64 added = 0;
                if (auto m2 = newRe.match(t2); m2.hasMatch()) added = m2.captured(1).toLongLong();
                if (r2.value(QStringLiteral("isError")).toBool() || !added) error = QStringLiteral("the new part's mass could not be made (%1)").arg(t2.section(QLatin1Char('\n'), 0, 0));
                else {
                    host.call(QStringLiteral("name_object"), {{"id", added}, {"name", QStringLiteral("New part")}, {"add_tags", QJsonArray{QStringLiteral("new")}}});
                    newMass = added;
                    massLine += QStringLiteral("\nnew part %1 (%2): run_command \"%3\"").arg(added).arg(q(b.relation), newLine);
                }
            }
            massLine += QStringLiteral("\nold and new: mass %1 tagged existing (built in an existing manner, %2; the style's moves skip it), relation %3%4")
                            .arg(mass)
                            .arg(q(b.finish), q(b.relation), newMass ? QStringLiteral(", the new part %1 tagged new").arg(newMass) : QString());
        }
    }
    // Card 74J: the programme's use said on the masses (a tag function:public ...), so Building Rules builds a memorial or a
    // gallery wing as one, not as homes with balconies (apply_move and ArchStyle read it). A given host keeps its own.
    if (error.isEmpty() && !b.function.empty() && mass && !a.value(QStringLiteral("host")).isDouble()) {
        QJsonArray ids{mass};
        if (newMass) ids.append(newMass);
        // card 74K: with the programme's storey heights and a quiet public building's windows (df::massTags)
        QJsonArray tags;
        QStringList said;
        for (const std::string& t : df::massTags(b)) tags.append(q(t)), said << q(t);
        const QJsonObject t1 = host.call(QStringLiteral("name_object"), {{"ids", ids}, {"add_tags", tags}});
        if (t1.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("the mass's use could not be said on it (%1)").arg(textOf(t1).section(QLatin1Char('\n'), 0, 0));
        else massLine += QStringLiteral("\nuse: %1 (tagged %2 on the mass%3)").arg(q(b.function), said.join(QStringLiteral(" ")), newMass ? QStringLiteral("es") : QString());
    }
    QStringList movesOut;
    QString lastAnswer, optionLine;
    auto sceneIds = [&] {
        QSet<qint64> s;
        for (const auto& v : host.ask({{"cmd", "scene"}}).value(QStringLiteral("objects")).toArray()) s.insert(qint64(v.toObject().value(QStringLiteral("id")).toDouble()));
        return s;
    };
    const QSet<qint64> before = sceneIds();
    // Card 74C9: the bridge on the mass, one ArchMove (the building on it is the bridge)
    if (bridge && mass && error.isEmpty()) {
        host.call(QStringLiteral("select"), {{"ids", QJsonArray{mass}}});
        const QString line = QStringLiteral("ArchMove Move=bridge Style=%1 Params=%2").arg(q(sc.id), q(bridgeParams));
        const QJsonObject r = host.call(QStringLiteral("run_command"), {{"command", line}});
        const QString t = textOf(r);
        if (r.value(QStringLiteral("isError")).toBool() || !t.contains(QStringLiteral("ArchMove: bridge added")))
            error = QStringLiteral("%1: %2").arg(line, t.section(QLatin1Char('\n'), 0, 1));
        else {
            movesOut << QStringLiteral("  bridge (run_command \"%1\")").arg(line);
            for (const QString& l : t.split(QLatin1Char('\n')))
                if (l.startsWith(QStringLiteral("  ")) && movesOut.size() < 24) movesOut << QStringLiteral("  ") + l;
        }
    }
    // card 74I: the moves built once: the last one applied with the others laid under it (each move once was a whole
    // building a move: 74F's tool time +142 %)
    for (size_t i = ch.moves.empty() ? 0 : ch.moves.size() - 1; i < ch.moves.size() && error.isEmpty(); ++i) {
        const df::Pick& p = ch.moves[i];
        QJsonObject am{{"id", q(p.id)}, {"target", newMass ? newMass : mass}, {"seed", seed}};  // card 74C1: the moves on the new part
        QJsonArray under;
        for (size_t k = 0; k < i; ++k) under.append(q(ch.moves[k].id));
        if (!under.isEmpty()) am["under"] = under;
        if (!g.style.empty() || sc.id != "neutral") am["style"] = q(sc.id);
        const QJsonObject r = host.call(QStringLiteral("apply_move"), am);
        const QString t = textOf(r);
        if (r.value(QStringLiteral("isError")).toBool()) {
            error = QStringLiteral("apply_move %1: %2").arg(q(p.id), t);
            break;
        }
        lastAnswer = t;
        QStringList ids;
        for (size_t k = 0; k <= i; ++k) ids << QStringLiteral("%1. %2").arg(k + 1).arg(q(ch.moves[k].id));
        movesOut << QStringLiteral("  %1 (one build: apply_move id=%2 target=%3 seed=%4%5)")
                        .arg(ids.join(QStringLiteral(", ")), q(p.id))
                        .arg(mass)
                        .arg(seed)
                        .arg(under.isEmpty() ? QString() : QStringLiteral(" under=[%1]").arg(ids.mid(0, ids.size() - 1).join(QStringLiteral(", "))));
        for (const QString& l : keyLines(t))
            if (!l.trimmed().startsWith(QStringLiteral("Checks"))) movesOut << l;  // the checks: once, at the end, on the whole
    }
    // Card 74C1 / 74C3 / 74I: no move chosen (an old building with its new part, repeated units, or no move fits this
    // type, said in the reading): ArchStyle builds the masses in the style alone, not a wrong move.
    if (error.isEmpty() && ch.moves.empty() && mass && !bridge) {
        QJsonArray ids{mass};
        if (newMass) ids.append(newMass);
        host.call(QStringLiteral("select"), {{"ids", ids}});
        const QString line = QStringLiteral("ArchStyle Style=%1").arg(q(sc.id));
        const QJsonObject r = host.call(QStringLiteral("run_command"), {{"command", line}});
        if (r.value(QStringLiteral("isError")).toBool()) error = QStringLiteral("%1: %2").arg(line, textOf(r).section(QLatin1Char('\n'), 0, 0));
        else if (b.existing || rep.on)
            movesOut << QStringLiteral("  ArchStyle Style=%1 on the %2 (no signature move chosen)").arg(q(sc.id), b.existing ? QStringLiteral("old and new masses") : QStringLiteral("unit (repeated)"));
        else
            movesOut << QStringLiteral("  (no move fits: ArchStyle Style=%1 on the mass)").arg(q(sc.id));
    }
    // A mass in a design option (design_options op=work_in before the call): its building joins that option, so
    // switching options shows one scheme at a time (apply_move bakes on the Building layers).
    if (error.isEmpty()) {
        const QString list = textOf(host.call(QStringLiteral("design_options"), {{"op", "list"}}));
        static const QRegularExpression optRe(QStringLiteral("^  (.+?)(?: \\(primary, shown\\)| \\(hidden\\)): \\d+ objects \\[([^\\]]*)\\]"));
        QString group, option;
        for (const QString& l : list.split(QLatin1Char('\n'))) {
            if (!l.startsWith(QLatin1Char(' ')) && l.contains(QStringLiteral(" (layer "))) group = l.section(QStringLiteral(" (layer "), 0, 0);
            else if (auto mm = optRe.match(l); mm.hasMatch())
                for (const QString& id : mm.captured(2).split(QStringLiteral(", "), Qt::SkipEmptyParts))
                    if (id.toLongLong() == mass) option = mm.captured(1);
            if (!option.isEmpty()) break;
        }
        if (!option.isEmpty()) {
            QJsonArray ids;
            for (qint64 id : sceneIds())
                if (!before.contains(id) && id != mass) ids.append(id);
            if (!ids.isEmpty()) {
                const QJsonObject r = host.call(QStringLiteral("design_options"), {{"op", "add"}, {"group", group}, {"option", option}, {"ids", ids}});
                optionLine = r.value(QStringLiteral("isError")).toBool()
                                 ? QStringLiteral("note: the building could not join design option %1 / %2: %3").arg(group, option, textOf(r).section(QLatin1Char('\n'), 0, 0))
                                 : QStringLiteral("The building (%1 objects) joined design option %2 / %3, where its mass is.").arg(ids.size()).arg(group, option);
            }
        }
    }
    const bool keep = error.isEmpty() && !dry;
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep}, {"steps", 1}, {"summary", QStringLiteral("design: ") + q(g.say).left(40)},
                                        {"note", error.isEmpty() ? QString() : QStringLiteral("intent design failed: %1").arg(error)}});
    QStringList out;
    if (!error.isEmpty()) {
        out << QStringLiteral("error: intent design failed: %1").arg(error)
            << (dry ? QStringLiteral("(dry run) The model is as it was.") : QStringLiteral("Taken back: the model is as it was before the intent (nothing to undo)."));
        out << q(df::readingText(b, sc, ch));
        return textResult(out.join(QLatin1Char('\n')), true);
    }
    out << (dry ? QStringLiteral("dry run: intent design made it on a copy; the model, the window and the undo history are as they were.")
                : QStringLiteral("intent design done as one undo step (%1); undo once takes it all back.")
                      .arg(ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] intent design"))));
    out << q(df::readingText(b, sc, ch)).trimmed();
    out << massLine;
    if (!optionLine.isEmpty()) out << optionLine;
    out << QStringLiteral("The moves, run in order (values drawn for seed %1, sized to the mass where the entry says so):").arg(seed);
    out << movesOut;
    // the checks of every move on the final building (the last apply_move measures them all)
    QStringList checks;
    bool inChecks = false;
    for (const QString& l : lastAnswer.split(QLatin1Char('\n'))) {
        if (l.startsWith(QStringLiteral("Checks"))) inChecks = true, checks << l;
        else if (inChecks && l.startsWith(QStringLiteral("- "))) checks << QStringLiteral("  ") + l;
        else inChecks = false;
    }
    if (bridge) out << QStringLiteral("Measure it: check checks=[\"style_fit\"] or read_building (span, deck_rise, parapet_height, support_count); vary it with "
                                     "ArchMove Move=bridge Replace=Yes Params={...} (describe_style name=moves lists the bridge's parameters) or another seed=.");
    else out << QStringLiteral("Signature checks on the final building:") << checks;
    if (!ch.options.empty()) {
        out << QStringLiteral("Options to offer (design_options op=create group=Design options=[\"A\", \"B\", ...], then op=work_in option=B and "
                              "intent op=design with the same say= and these moves; or the same moves with another seed=):");
        char letter = 'B';
        for (const auto& o : ch.options) {
            QStringList ids;
            for (const auto& id : o) ids << QStringLiteral("\"%1\"").arg(q(id));
            out << QStringLiteral("  %1: moves=[%2]").arg(QChar(letter++)).arg(ids.join(QStringLiteral(", ")));
        }
    }
    out << QStringLiteral("then: screenshot view=\"Perspective\" from=\"SW\" and look at the signature first; describe_move ID for a move's ranges; "
                          "apply_move id= target= seed= to vary one move; get_guide topic=design_moves for the whole flow.");
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::design

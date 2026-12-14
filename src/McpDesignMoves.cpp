// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74B: find_moves, describe_move and apply_move (McpDesignMoves.h).
#include "McpDesignMoves.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

#include "core/arch/DesignMoves.h"

namespace dnmcp::designmoves {

namespace dm = dn::arch::design_moves;

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject text(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString q(const std::string& s) { return QString::fromStdString(s); }

// "house low", "house, low" or ["house", "low"]: the words.
std::vector<std::string> wordsOf(const QJsonValue& v)
{
    std::vector<std::string> out;
    auto add = [&](const QString& s) {
        for (const QString& w : s.split(QRegularExpression(QStringLiteral("[\\s,;/]+")), Qt::SkipEmptyParts)) out.push_back(w.toLower().toStdString());
    };
    if (v.isArray())
        for (const auto& x : v.toArray()) add(x.toString());
    else add(v.toString());
    return out;
}

}  // namespace

QJsonArray tools()
{
    QJsonObject find{
        {"name", "find_moves"},
        {"description",
         QStringLiteral("Card 74B: finds design moves (data/design_moves: a reusable design action with its variation, e.g. resident-set "
                        "coloured awnings, an umbrella roof, low stilts) by the client's own words, English or Chinese: the effect wanted, "
                        "the situation, the problem (\"河边的小民宿\", \"70 年代板楼改造\", \"a bus stop in a small town\", \"the facade is "
                        "monotonous\"). Best first, each with the phrases that matched, how it fits (typology, storeys, climate, site), its "
                        "status (ready runs; partial and needs_op say what is missing and the workaround), and with= the moves already chosen: "
                        "conflicts pushed down and said, pairs pulled up. Facts not given are read from the words and said. Then "
                        "describe_move, then apply_move. Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"query", prop("string", QStringLiteral("The client's words: '河边的小民宿', 'old slab block, the facade is monotonous'."))},
                                  {"typology", prop("string", QStringLiteral("Building types: slab point tower house low long cluster pavilion courtyard public (default: read from the words)."))},
                                  {"scale", prop("string", QStringLiteral("Storeys: a number ('5'), or small, low, mid, high, tower."))},
                                  {"climate", prop("string", QStringLiteral("temperate hot hot-humid hot-dry cold (default: read from the words)."))},
                                  {"site", prop("string", QStringLiteral("urban street slope riverside forest desert coast plot campus village (default: read from the words)."))},
                                  {"limit", prop("integer", QStringLiteral("At most this many (default 8)."))},
                                  {"with", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                       {"description", "Ids of moves already chosen: conflicts with them are pushed down, pairs pulled up."}}}}}}}};
    QJsonObject describe{
        {"name", "describe_move"},
        {"description",
         QStringLiteral("Card 74B: one design move whole (the entry as written: found_by, applies, steps with their ranges, the state "
                        "distribution, fixed, pairs and conflicts, checks, status, cases), its steps drawn for a seed (each value and the range "
                        "it came from) and an apply_move call that runs it. name=schema gives the format. Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"name", prop("string", QStringLiteral("A move's id (resident-awnings, umbrella-roof ...), or schema."))},
                                  {"seed", prop("integer", QStringLiteral("The seed its ranges are drawn with (default 1)."))}}},
                     {"required", QJsonArray{"name"}}}}};
    QJsonObject apply{
        {"name", "apply_move"},
        {"description",
         QStringLiteral("Card 74B: runs a design move on a mass (a closed solid) or on a building ArchStyle, BuildingFromMass or an earlier "
                        "apply_move made (target= any of its objects): the building is made again in its style (or style=, else neutral) "
                        "with the moves applied before and this one laid over, as one undo step; the mass stays hidden under it. Answers the "
                        "values drawn for the seed, every unit's state as drawn (each home's awnings, each shutter leaf), what each step did, "
                        "and the entry's checks with the values measured. params={\"<step>.<key>\": value} sets a value or a range first "
                        "(describe_move lists the keys). A needs_op move is refused with what is missing and the workaround. Modeling.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"id", prop("string", QStringLiteral("The design move's id (find_moves finds them)."))},
                                  {"target", prop("integer", QStringLiteral("A mass's id, or one object of a building (get_scene lists them)."))},
                                  {"params", QJsonObject{{"type", "object"}, {"description", "Values set before drawing: {\"0.depth\": 1.4} (step 0's depth), or {\"depth\": [1.2, 1.4]}."}}},
                                  {"seed", prop("integer", QStringLiteral("The seed the values are drawn with (default 1); another seed, another variation."))},
                                  {"style", prop("string", QStringLiteral("The style to build in (default: the building's own, else neutral)."))},
                                  {"under", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                        {"description", "Card 74I: design moves laid under this one in the same build, each with this seed (two or three moves built once; their values and checks answered too)."}}}}},
                     {"required", QJsonArray{"id", "target"}}}}};
    return {find, describe, apply};
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e = {
        {"find_moves", "{\"query\": \"河边的小民宿\", \"limit\": 5}",
         "The design moves for a small guesthouse by a river, best first (low stilts, an umbrella roof ...), each with why; typology house and "
         "site riverside are read from the words."},
        {"describe_move", "{\"name\": \"resident-awnings\", \"seed\": 3}",
         "The coloured-awnings move whole, its steps drawn for seed 3 and an apply_move call; name=schema gives the format."},
        {"apply_move", "{\"id\": \"resident-awnings\", \"target\": 1, \"seed\": 3}",
         "Mass 1 made into a building with residents' awnings (one undo step): the depth drawn, each home's panels and how far each is "
         "down, and the awning_variety check with its value."},
    };
    return e;
}

std::optional<QJsonObject> call(const QString& name, const QJsonObject& a, const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (name == u"find_moves") {
        dm::Query qy;
        qy.words = a.value(QStringLiteral("query")).toString().trimmed().toStdString();
        qy.typology = wordsOf(a.value(QStringLiteral("typology")));
        qy.climate = wordsOf(a.value(QStringLiteral("climate")));
        qy.site = wordsOf(a.value(QStringLiteral("site")));
        const QJsonValue sc = a.value(QStringLiteral("scale"));
        qy.storeys = sc.isDouble() ? sc.toInt() : dm::storeysOfScale(sc.toString().toStdString());
        if (!sc.isUndefined() && !sc.toString().isEmpty() && qy.storeys <= 0)
            return text(QStringLiteral("find_moves: scale is a number of storeys or small, low, mid, high, tower (not \"%1\").").arg(sc.toString()), true);
        qy.limit = a.value(QStringLiteral("limit")).toInt(8);
        for (const std::string& w : wordsOf(a.value(QStringLiteral("with")))) {
            if (!dm::entry(w)) {
                const std::string near = dm::nearestIds(w);
                return text(QStringLiteral("find_moves: with names no design move \"%1\"%2.").arg(q(w), near.empty() ? QString() : QStringLiteral(" (") + q(near) + QLatin1Char(')')), true);
            }
            qy.with.push_back(w);
        }
        if (qy.words.empty() && qy.typology.empty() && qy.climate.empty() && qy.site.empty() && qy.storeys <= 0)
            return text(QStringLiteral("find_moves needs query= (the client's words) or typology= / site= / climate= / scale=."), true);
        static const std::vector<std::string> kTypes = {"any", "slab", "point", "tower", "house", "low", "long", "cluster", "pavilion", "courtyard", "public"},
                                              kClimates = {"any", "temperate", "hot", "hot-humid", "hot-dry", "cold"},
                                              kSites = {"any", "urban", "street", "slope", "riverside", "forest", "desert", "coast", "plot", "campus", "village"};
        auto known = [&](const std::vector<std::string>& given, const std::vector<std::string>& words, const char* what) -> QString {
            for (const std::string& w : given)
                if (std::find(words.begin(), words.end(), w) == words.end()) {
                    QStringList l;
                    for (const auto& x : words) l << q(x);
                    return QStringLiteral("find_moves: %1 \"%2\" is none of %3.").arg(QLatin1String(what), q(w), l.join(QStringLiteral(", ")));
                }
            return {};
        };
        for (const QString& err : {known(qy.typology, kTypes, "typology"), known(qy.climate, kClimates, "climate"), known(qy.site, kSites, "site")})
            if (!err.isEmpty()) return text(err, true);
        return text(q(dm::findText(dm::find(qy))));
    }
    if (name == u"describe_move") {
        const QString n = a.value(QStringLiteral("name")).toString().trimmed();
        if (n.isEmpty()) return text(QStringLiteral("describe_move needs name= (a move's id: find_moves finds them; schema for the format)."), true);
        if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0) return text(q(dm::formatText()));
        std::string why;
        const std::string t = dm::describeText(n.toStdString(), a.value(QStringLiteral("seed")).toInt(1), why);
        if (t.empty()) return text(QStringLiteral("describe_move: ") + q(why) + QLatin1Char('.'), true);
        return text(q(t));
    }
    if (name == u"apply_move") {
        if (!ask) return text(QStringLiteral("apply_move needs Sophicfire's window (the mass is in its model)."), true);
        const QString id = a.value(QStringLiteral("id")).toString().trimmed();
        if (id.isEmpty()) return text(QStringLiteral("apply_move needs id= (a design move: find_moves finds them) and target= (a mass's id)."), true);
        if (!a.value(QStringLiteral("target")).isDouble())
            return text(QStringLiteral("apply_move needs target= : a mass's id (a closed solid), or one object of a building (get_scene lists them)."), true);
        QJsonObject req = a;
        req["cmd"] = QStringLiteral("design_move");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) {
            const QString e = r.value(QStringLiteral("error")).toString();
            return text(QStringLiteral("apply_move: ") + (e.isEmpty() ? QStringLiteral("no answer") : e), true);
        }
        return text(r.value(QStringLiteral("text")).toString());
    }
    return std::nullopt;
}

}  // namespace dnmcp::designmoves

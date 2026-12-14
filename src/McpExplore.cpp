// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C: MCP's explore tool (McpExplore.h).
#include "McpExplore.h"

#include <QJsonArray>
#include <QStringList>

namespace dnmcp::explore {

const char* const kInstructions =
    "\n\nExploring a design space (card 72C): when the user wants options rather than one answer, build a node graph with "
    "sliders into an Evolutionary Solver's Genome and the numbers to judge by into its Fitness (several links: several "
    "objectives; set their goals with explore op=run objectives=[{\"name\": \"Area\", \"goal\": \"max\"}, ...]), the "
    "geometry into Show. explore op=run (mode=pareto) finds the Pareto front and answers a few representative solutions as "
    "a sheet of thumbnails: show it to the user and ask which they like; op=pick ids=[...] records their choice (the next "
    "op=run starts from it). mode=interactive draws a generation of candidates; op=pick ids=[...] breeds the next one from "
    "the picks. op=list filter=\"Area > 1000\" and op=cluster k= read the catalogue; op=restore id= switches the model to "
    "one; op=to_options ids=[...] keeps them as design options to compare, op=to_asset id= as an asset.";

const char* const kExampleArguments =
    "{\"op\": \"run\", \"mode\": \"pareto\", \"objectives\": [{\"name\": \"Area\", \"goal\": \"max\"}, {\"name\": \"Facade\", \"goal\": \"min\"}], "
    "\"population\": 32, \"generations\": 20, \"show\": 4}";
const char* const kExampleNote =
    "The solver's Pareto front between floor area (larger is better) and facade area (smaller is better); the answer lists "
    "the front and shows four representative solutions as thumbnails. Then op=pick ids=[...] with the user's choice.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString columnsText(const QJsonObject& r)
{
    const QJsonObject c = r.value(QStringLiteral("columns")).toObject();
    QStringList p, m;
    for (const auto& v : c.value(QStringLiteral("params")).toArray()) p << v.toString();
    for (const auto& v : c.value(QStringLiteral("metrics")).toArray()) m << v.toString();
    if (p.isEmpty() && m.isEmpty()) return {};
    return QStringLiteral("parameters: %1; objectives and metrics: %2").arg(p.join(QStringLiteral(", ")), m.join(QStringLiteral(", ")));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "explore"},
            {"description",
             QStringLiteral("Explore a design space with the node editor's Evolutionary Solver (solver.evolve: sliders or gene pools into "
                            "Genome, the numbers to judge by into Fitness, several links being several objectives; the geometry into "
                            "Show; extra numbers into Metrics). op=run mode=pareto (default) finds the Pareto front of the objectives "
                            "(NSGA-II; with 3 or more objectives NSGA-III's reference-point niching, niching=auto|crowding|reference; "
                            "population=, generations=, seed=; objectives=[{name, goal: max|min}] names them and sets their "
                            "goals) and answers the front, its hypervolume (larger is better; with the reference point and per generation) and `show` representative solutions (default 4) as a sheet of thumbnails "
                            "drawn from one fixed view; the user's picks start the search when there are some (from_picks=false: not). "
                            "op=run mode=interactive draws a generation of count= candidates (bred from the picks when there are "
                            "some); op=pick ids=[...] marks the user's picks (add=true keeps earlier ones) and, after an interactive "
                            "generation, breeds the next one from them (breed=false: only mark; restore=true with one id switches the "
                            "graph to it). op=list [filter=\"Area > 1000 and Facade < 3000\" cluster= round= picked= front= limit=] the "
                            "catalogue of solutions (parameters, objectives, metrics, thumbnail); op=cluster [k= (0: chosen by the "
                            "silhouette) filter=] groups them and answers one per cluster; op=restore id= switches the graph (and the "
                            "model) to that solution (one undo step); op=to_options ids=[...] group= bakes them as design options to "
                            "compare (design_options op=table); op=to_asset id= name= saves one as an asset of the user's library; "
                            "op=clear empties the catalogue. solver= the solver node's id when the graph has several. list only "
                            "reads; the others need Modeling.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"run", "list", "pick", "cluster", "restore", "to_options", "to_asset", "clear"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"pareto", "interactive"}}, {"description", "run: the Pareto front (default) or a generation to pick from."}}},
                                      {"solver", prop("integer", QStringLiteral("The Evolutionary Solver node's id (default: the only one)."))},
                                      {"objectives", QJsonObject{{"type", "array"},
                                                                 {"items", QJsonObject{{"type", "object"},
                                                                                       {"properties", QJsonObject{{"name", prop("string", QStringLiteral("Its name."))},
                                                                                                                  {"goal", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"max", "min"}}}}}}}},
                                                                 {"description", "run: each objective's name and goal, in the order they flow into Fitness."}}},
                                      {"population", prop("integer", QStringLiteral("run mode=pareto: genomes a generation (default 32)."))},
                                      {"generations", prop("integer", QStringLiteral("run mode=pareto: generations (default 25)."))},
                                      {"seed", prop("integer", QStringLiteral("run, pick, cluster: the random seed (the same seed, the same answer)."))},
                                      {"show", prop("integer", QStringLiteral("run mode=pareto: representatives answered (default 4)."))},
                                      {"niching", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "crowding", "reference"}},
                                                              {"description", "run mode=pareto: how the front is kept spread: auto (reference points for 3+ objectives, NSGA-III), crowding (NSGA-II) or reference."}}},
                                      {"keep", prop("integer", QStringLiteral("run mode=pareto: front members kept in the catalogue (default 40)."))},
                                      {"from_picks", prop("boolean", QStringLiteral("run: start from the user's picks (default true)."))},
                                      {"count", prop("integer", QStringLiteral("run mode=interactive, pick: candidates a generation (default 12)."))},
                                      {"mutation", prop("number", QStringLiteral("run mode=interactive, pick: how far children move, a share of each range (default 0.12)."))},
                                      {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "pick, to_options: the solutions' numbers (#id)."}}},
                                      {"id", prop("integer", QStringLiteral("restore, to_asset: one solution's number."))},
                                      {"add", prop("boolean", QStringLiteral("pick: keep the earlier picks too."))},
                                      {"breed", prop("boolean", QStringLiteral("pick: breed the next generation from the picks (default: after an interactive generation)."))},
                                      {"restore", prop("boolean", QStringLiteral("pick: with one id, switch the graph to it too."))},
                                      {"filter", prop("string", QStringLiteral("list, cluster: conditions on columns, e.g. \"Area > 1000 and Facade < 3000\"."))},
                                      {"cluster", prop("integer", QStringLiteral("list: only this cluster (1 ...)."))},
                                      {"round", prop("integer", QStringLiteral("list: only this round."))},
                                      {"picked", prop("boolean", QStringLiteral("list: only the picked."))},
                                      {"front", prop("boolean", QStringLiteral("list: only those on a Pareto front."))},
                                      {"limit", prop("integer", QStringLiteral("list: at most this many (default 24)."))},
                                      {"k", prop("integer", QStringLiteral("cluster: how many clusters (0 or none: chosen by the silhouette)."))},
                                      {"group", prop("string", QStringLiteral("to_options: the design option group (default Explore)."))},
                                      {"name", prop("string", QStringLiteral("to_asset: the asset's name."))},
                                      {"image", prop("boolean", QStringLiteral("run, pick, list, cluster: give the sheet of thumbnails (default true)."))},
                                      {"chart", prop("boolean", QStringLiteral("run mode=pareto: also the window's picture (scatter and parallel coordinates)."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"explore") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    static const QStringList ops{QStringLiteral("run"),     QStringLiteral("list"),       QStringLiteral("pick"),     QStringLiteral("cluster"),
                                 QStringLiteral("restore"), QStringLiteral("to_options"), QStringLiteral("to_asset"), QStringLiteral("clear")};
    if (!ops.contains(op)) return textResult(QStringLiteral("explore: op is one of ") + ops.join(QStringLiteral(", ")) + QStringLiteral("."), true);
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("explore");
    req["op"] = op;
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("explore: ") + r.value(QStringLiteral("error")).toString(), true);
    QStringList out;
    if (r.contains(QStringLiteral("status"))) out << r.value(QStringLiteral("status")).toString();
    if (op == u"run") {
        out << QStringLiteral("round %1 (%2): %3 kept in the catalogue (%4 in all), %5 s")
                   .arg(r.value(QStringLiteral("round")).toInt())
                   .arg(r.value(QStringLiteral("mode")).toString())
                   .arg(r.value(QStringLiteral("ids")).toArray().size())
                   .arg(r.value(QStringLiteral("catalogue_size")).toInt())
                   .arg(r.value(QStringLiteral("seconds")).toDouble());
        if (const QString c = columnsText(r); !c.isEmpty()) out << c;
        const QJsonArray front = r.value(QStringLiteral("front")).toArray();
        if (!front.isEmpty()) {
            out << QStringLiteral("Pareto front (%1, by the first objective):").arg(front.size());
            for (const auto& v : front) out << QStringLiteral("  ") + v.toString();
        }
    }
    if (op == u"list")
        out << QStringLiteral("%1 of %2 solutions (round %3, %4 clusters)%5")
                   .arg(r.value(QStringLiteral("total")).toInt())
                   .arg(r.value(QStringLiteral("catalogue_size")).toInt())
                   .arg(r.value(QStringLiteral("round")).toInt())
                   .arg(r.value(QStringLiteral("clusters")).toInt())
                   .arg(r.value(QStringLiteral("total")).toInt() > r.value(QStringLiteral("entries")).toArray().size()
                            ? QStringLiteral(" (first %1)").arg(r.value(QStringLiteral("entries")).toArray().size())
                            : QString())
            << columnsText(r);
    if (op == u"cluster") {
        QStringList sizes;
        for (const auto& v : r.value(QStringLiteral("sizes")).toArray()) sizes << QString::number(v.toInt());
        out << QStringLiteral("%1 clusters (sizes %2; silhouette %3); one solution a cluster:")
                   .arg(r.value(QStringLiteral("k")).toInt())
                   .arg(sizes.join(QStringLiteral(", ")))
                   .arg(r.value(QStringLiteral("silhouette")).toDouble());
    }
    if (op == u"to_options") out << QStringLiteral("design_options op=table group=%1 compares them.").arg(r.value(QStringLiteral("group")).toString());
    if (op == u"to_asset") out << QStringLiteral("assets op=place asset=%1 places it.").arg(r.value(QStringLiteral("asset")).toString());
    const QJsonArray entries = r.value(QStringLiteral("entries")).toArray();
    if (!entries.isEmpty()) {
        out << (op == u"run" && r.value(QStringLiteral("mode")).toString() == u"pareto" ? QStringLiteral("representative solutions (show these to the user):")
                                                                                         : QStringLiteral("solutions:"));
        for (const auto& v : entries) out << QStringLiteral("  ") + v.toObject().value(QStringLiteral("line")).toString();
    }
    if (op == u"run" || (op == u"pick" && r.value(QStringLiteral("bred")).toBool()))
        out << QStringLiteral("Next: explore op=pick ids=[...] with the ones the user likes%1.")
                   .arg(r.value(QStringLiteral("mode")).toString() == u"pareto" ? QStringLiteral(" (the next op=run starts from them), or op=restore id= to see one in the model")
                                                                                 : QStringLiteral(" (the next generation is bred from them)"));
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", out.join(QLatin1Char('\n'))}}};
    if (r.contains(QStringLiteral("sheet"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("sheet")).toString()}, {"mimeType", "image/png"}});
    if (r.contains(QStringLiteral("chart"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("chart")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

}  // namespace dnmcp::explore

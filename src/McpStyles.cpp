// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A: describe_style and find_styles (McpStyles.h). Card 49F: the own styles, how a style is said, write_style
// and compare_styles.
#include "McpStyles.h"

#include <QJsonDocument>

#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/FormStyleOwn.h"
#include "core/FormStylePhrase.h"
#include "core/JewelryMoves.h"
#include "core/StyleFit.h"
#include "core/Vehicle.h"          // card 67E: describe_style kind=vehicle
#include "core/VehicleLanguage.h"
#include "core/PausedDomains.h"  // card PAUSEAI
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleLookup.h"
#include "core/arch/ArchStylePhrase.h"
#include "core/arch/MassRoles.h"  // card 74C1
#include "core/arch/RepeatUnit.h"  // card 74C3
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"

namespace dnmcp::styles {

namespace st = dn::arch::style;

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject text(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString q(const std::string& s) { return QString::fromStdString(s); }

// Card 49F: the window's own styles (the document's, the user's) handed to the lookups here; none when no window.
void syncOwn(const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (!ask) return;
    const QJsonObject r = ask({{"cmd", "styles"}});
    if (!r.value(QStringLiteral("ok")).toBool()) return;
    auto texts = [&](const char* key) {
        std::vector<std::string> out;
        for (const auto& v : r.value(QLatin1String(key)).toArray()) out.push_back(v.toString().toStdString());
        return out;
    };
    st::setOwnStyles(st::Origin::User, texts("user"));
    st::setOwnStyles(st::Origin::Document, texts("document"));
    // Card 61D: the form languages kept in the document and the user's folder too.
    dn::style::formsMutable().setOwnStyles(dn::style::Origin::User, texts("form_user"));
    dn::style::formsMutable().setOwnStyles(dn::style::Origin::Document, texts("form_document"));
}

QString errorOf(const QJsonObject& r)
{
    const QString e = r.value(QStringLiteral("error")).toString();
    return e.isEmpty() ? QStringLiteral("no answer") : e;
}

// Card 61A: describe_style for form languages: kind=form, or a name only a form language has. Nothing when it is not
// about a form language.
std::optional<QJsonObject> describeForm(const QJsonObject& a)
{
    namespace fs = dn::style;
    const QString kind = a.value(QStringLiteral("kind")).toString().trimmed().toLower();
    const QJsonValue sv = a.value(QStringLiteral("style"));
    const QString n = a.value(QStringLiteral("name")).toString().trimmed(),
                  own = sv.isObject() ? QString::fromUtf8(QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact)) : sv.toString().trimmed(),
                  mix = a.value(QStringLiteral("mix")).toString().trimmed();
    const std::string given = own.isEmpty() ? n.toStdString() : own.toStdString();
    // Card 67E: vehicles (core/Vehicle.h): the 24 categories and 16 form languages, one of them, the package's fields,
    // or the language moves.
    if (kind == u"vehicle") {
        namespace vh = dn::vehicle;
        if (n.isEmpty()) return text(q(vh::listText()) + QStringLiteral("\n(describe_style kind=vehicle name=ID for one; name=schema the package's values and measures; name=moves the languages' moves; "
                                                                        "intent op=vehicle say=\"...\" builds one.)"));
        if (n.compare(QStringLiteral("moves"), Qt::CaseInsensitive) == 0) return text(q(vh::languageMovesText()));
        if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0) {
            QString out = QStringLiteral("The package's values (Vehicle Name=value in the model's units for lengths, degrees for angles; intent op=vehicle values= in metres):");
            for (const std::string& f : vh::numberFields()) out += QLatin1Char(' ') + q(f);
            out += QStringLiteral("\nThe criteria's measures (recognition.criteria, check style_fit kind=vehicle):");
            for (const auto& [m, w] : vh::measureNames()) out += QStringLiteral("\n  ") + q(m) + QStringLiteral(": ") + q(w);
            return text(out);
        }
        const std::string d = vh::describeText(n.toStdString());
        if (d.empty()) return text(QStringLiteral("describe_style kind=vehicle: no category or form language \"%1\" (name left out lists them).").arg(n), true);
        return text(q(d));
    }
    // Card 66C: the jewelry moves (core/JewelryMoves.h), each with its parameters' ranges.
    if (n.compare(QStringLiteral("moves"), Qt::CaseInsensitive) == 0 && own.isEmpty() && kind == u"jewelry")
        return text(q(dn::jewelry::moves::movesText()));
    // Card 74C1: the mass roles (old and new: the six relations and their joints).
    if (n.compare(QStringLiteral("roles"), Qt::CaseInsensitive) == 0 && own.isEmpty() && kind != u"form" && kind != u"jewelry")
        return text(q(dn::arch::roles::relationsText()));
    // Card 74C3: repeat_unit (one unit repeated: step_down, scatter, groups, line, radial, stagger_line).
    if ((n.compare(QStringLiteral("repeat"), Qt::CaseInsensitive) == 0 || n.compare(QStringLiteral("repeat_unit"), Qt::CaseInsensitive) == 0) && own.isEmpty() &&
        kind != u"form" && kind != u"jewelry")
        return text(q(dn::arch::repeat::text()));
    // Card 65B: an architectural style's signature moves (core/arch/StyleMoves.h); with no kind, both lists.
    if (n.compare(QStringLiteral("moves"), Qt::CaseInsensitive) == 0 && own.isEmpty() && kind != u"form")
        return text(q(dn::arch::moves::movesText()) + (kind == u"arch" ? QString() : QStringLiteral("\n\n(kind=form) ") + q(dn::form::movesText())));
    if (kind == u"arch") return std::nullopt;
    if (kind != u"form") {
        if (n.isEmpty() && own.isEmpty()) return std::nullopt;
        if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0) return std::nullopt;
        if (fs::kindOf(given, "arch") != "form") return std::nullopt;
    }
    if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0)
        return text(QStringLiteral("The form language format (data/form_styles/schema.json). Write a JSON object with id, optionally parent (a language it "
                                   "inherits: write only what differs), and any of the layers; sizes are shares of the shape's own size, angles in "
                                   "degrees. Check it with describe_style kind=form style={...}; use it with FormStyle Style={...} or intent "
                                   "op=form_style style={...}. Designers and sculptors are references only: methods, never a work's outline or "
                                   "dimensions.\n\n") +
                    q(dn::json::write(fs::forms().schema(), 2)));
    if (n.compare(QStringLiteral("moves"), Qt::CaseInsensitive) == 0) return text(q(dn::form::movesText()));
    if (n.compare(QStringLiteral("criteria"), Qt::CaseInsensitive) == 0) return text(q(dn::form::criteriaText()));
    if (n.isEmpty() && own.isEmpty() && mix.isEmpty()) {
        QString out = QStringLiteral("Form languages in the library (kind form; describe_style kind=form name=ID for one, name=schema the format, name=moves "
                                     "the operations, name=criteria the measures; find_styles kind=form to search):\n");
        for (const std::string& id : fs::forms().libraryIds()) {
            if (dn::paused::formStyleDomain(id)) continue;  // card FORMUSE: a paused form language is not offered
            dn::json::Value s;
            std::string why;
            if (fs::forms().resolve(id, s, why)) out += QStringLiteral("- ") + q(fs::forms().oneLine(s)) + QLatin1Char('\n');
        }
        // Card 61D: the document's and the user's own.
        if (const std::string own = dn::form::own::ownList(); !own.empty())
            out += QStringLiteral("\nThis document's and the user's own form languages (write_style kind=form keeps one):\n") + q(own);
        return text(out);
    }
    dn::json::Value s;
    std::string why;
    if (!fs::forms().resolve(given, s, why)) return text(QStringLiteral("describe_style kind=form: ") + q(why), true);
    if (!mix.isEmpty()) {
        fs::Mix m;
        dn::json::Value mixed;
        if (!fs::forms().readMix(mix.toStdString(), m, why) || !fs::forms().mix(s, m, mixed, why)) return text(QStringLiteral("describe_style kind=form: ") + q(why), true);
        s = mixed;
    }
    if (a.value(QStringLiteral("format")).toString() == u"json") return text(q(dn::json::write(s)));
    return text(QStringLiteral("kind: form (a form language).\n") + (own.isEmpty() ? QString() : QStringLiteral("The form language is right.\n")) +
                q(fs::describeForm(s)));
}

}  // namespace

QJsonArray tools()
{
    QJsonObject describe{
        {"name", "describe_style"},
        {"description",
         QStringLiteral("An architectural style's every layer (about: names, period, region, principles, architects, works; proportion; massing; "
                        "plan; composition; elements; roof; materials; site) and where it sits in the library (what it inherits, its "
                        "children). name=schema gives the format to write a style of your own (JSON, a parent and only the differences); "
                        "style={...} checks one you wrote and shows it whole (each mistake named with what may go there); mix= mixes "
                        "(\"classical 0.7, modernist 0.3; roof=chinese-courtyard\"); format=json gives the whole style as JSON (to wire into "
                        "Architectural Style's Style input, or Building Rules' Style). No name: the list of styles, then this document's and the "
                        "user's own (card 49F: write_style keeps one). Card 61A: kind=form for form languages (hard surface, organic hard surface, "
                        "abstract sculpture: describe_style kind=form name=schema their format, name=moves the operations a language's sequence "
                        "may use, name=criteria what its recognition criteria may measure); a name is looked up in both kinds and the answer "
                        "says which. Card 65B: name=moves (kind=arch) lists an architectural style's signature moves (its moves layer: wall "
                        "plates, light slits, a stick lattice, a folded roof ...) with where they act and their parameters. Card 65G: a style's "
                        "answer starts with what to model from: its signature moves in the order they run (with their parameters, and the "
                        "parent they come from), its recognition criteria (each with the moves that move its measure), its type and scale, "
                        "its materials and how it differs from its close relatives; get_guide topic=style_loop gives the loop (build, check "
                        "style_fit, add moves, check again). Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"name", prop("string", QStringLiteral("A style's id or name (classical, modernist, 中式合院 ...), or schema."))},
                                  {"style", prop("string", QStringLiteral("A style written as JSON text (checked, its parent laid under it)."))},
                                  {"mix", prop("string", QStringLiteral("Styles with weights and layers from one: \"classical 0.7, modernist 0.3; roof=chinese-courtyard\"."))},
                                  {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"text", "json"}}, {"description", "text (default) or json."}}},
                                  {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"arch", "form", "jewelry", "vehicle"}},
                                                       {"description", "Card 61A: arch (architectural styles) or form (form languages: hard surface, organic hard surface, "
                                                                       "abstract sculpture). Left out: the name is looked up in both (architecture first when both have it). "
                                                                       "Card 66C: jewelry with name=moves lists the jewelry moves with their parameters." +
                                                                       (dn::paused::styleKindDomain("vehicle") ? QString() :  // card PAUSEAI: not while paused
                                                                       QStringLiteral(" Card 67E: vehicle lists the 24 vehicle "
                                                                       "categories and 16 form languages (name=ID one, name=schema the package's values and measures, name=moves the languages' moves)."))}}}}}}}};
    QJsonObject find{
        {"name", "find_styles"},
        {"description",
         QStringLiteral("Finds architectural styles by words (in their names in English and Chinese, keywords, summary, principles, "
                        "architects, works), and by period, region or architect; best first, each with its id, names, one line and why it "
                        "matched. Card 49F: the words are read as people say a style too, English or Chinese: \"in the style of Le Corbusier\", "
                        "\"after Mies's Barcelona Pavilion\", \"like Wright but with a pitched roof\", \"70% modern 30% Chinese\", \"Mies's facade "
                        "with a Huizhou roof\", \"late Corbusier\", \"参考密斯的巴塞罗那馆\", \"像赖特那样，但用坡屋顶\", \"七分现代三分中式\": first a table "
                        "of the styles read, their shares, the layers taken from one, the work, the changes (\"pitched roof\" -> roof.type gable), "
                        "names the library lacks, then the ArchStyle line, the Architectural Style node's inputs and write_style phrase= to keep "
                        "it all. Then describe_style name=ID, or put the id in Building Rules' Style input (or ArchStyle Style=ID). A style the "
                        "library lacks (an architect, a work, a movement): write it (describe_style name=schema) and keep it with write_style. "
                        "Card 61A: kind=form finds form languages (hard surface, organic hard surface, abstract sculpture) by words, family, "
                        "designer or sculptor (architect=); left out, the form languages the words match follow the architectural styles, "
                        "each line marked [form]. Card 65G: move= finds the styles that use a signature move (move=stick_lattice, "
                        "move=\"fine-stick lattice\", or a query that only asks it: \"which styles use a fine-stick lattice\", \"哪些风格用光缝\"), "
                        "typology= the styles of a plan type (courtyard, siheyuan, round ...; court: any with a court), material= by a word in "
                        "their materials (brick, timber, 砖); together, the styles that match them all, each with why and where it inherits "
                        "it from. Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"query", prop("string", QStringLiteral("Words or a phrase: 'pilotis white', 'like Wright but with a flat roof', '七分现代三分中式'."))},
                                  {"period", prop("string", QStringLiteral("A period or a year: '1920', 'Ming', 'contemporary'."))},
                                  {"region", prop("string", QStringLiteral("A region: 'Europe', 'China', 'Japan'."))},
                                  {"architect", prop("string", QStringLiteral("An architect's name (styles that refer to them)."))},
                                  {"limit", prop("integer", QStringLiteral("At most this many (default 10; 40 with move=, typology=, material=)."))},
                                  {"move", prop("string", QStringLiteral("Card 65G: styles whose signature moves include this move: its id or words (stick_lattice, 'fine-stick lattice', 光缝); describe_style name=moves lists them."))},
                                  {"typology", prop("string", QStringLiteral("Card 65G: styles of this plan type (courtyard, siheyuan, round, gallery, skywell, fortress, staggered, point, row, single; or court: any style with a court)."))},
                                  {"material", prop("string", QStringLiteral("Card 65G: styles with this word in their materials' names (brick, timber, rammed earth, 砖, 木 ...)."))},
                                  {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"arch", "form"}},
                                                       {"description", "Card 61A: arch or form only. Left out: architectural styles as before, then the form languages the words match, each line saying its kind."}}}}}}}};
    QJsonObject write{
        {"name", "write_style"},
        {"description",
         QStringLiteral("Card 49F: keeps an architectural style of your own in the open document (saved with the file, one undo step, never in "
                        "the library), used by its id like a library style (ArchStyle Style=ID, the Architectural Style node, describe_style, "
                        "find_styles, compare_styles). style={...}: one you wrote for an architect, a work or a movement the library lacks, in "
                        "the format (describe_style name=schema): an id (lower-case words with dashes, not a library id), a parent among the "
                        "library's styles (find_styles by its manner) and only what differs; about with names in both languages, principles, "
                        "works with features (manner only, never a work's plan or dimensions); checked, each mistake named. phrase=\"...\": "
                        "the style as said (find_styles reads it the same way: styles, shares, layers, a work, changes) made into one, with "
                        "id= (and name=, name_zh=). to=user also saves it to the user's own styles (every document finds it); save=ID saves "
                        "one already in the document; remove=ID takes one away (to=user: from the saved ones); list=true lists the "
                        "document's and the saved ones (Read Only). Modeling. Card 61D: kind=form does the same for form languages (a "
                        "designer, sculptor or movement the library lacks, written in the form format: describe_style kind=form name=schema; "
                        "a parent among the library's, the method only: principles and works' features in your own words, never a work's "
                        "outline or dimensions or a brand; checked, then used as FormStyle Style=ID, intent op=form_style style=ID, "
                        "compare_styles kind=form); phrase= reads it as find_styles kind=form does (\"七分流线三分机械\"); a style whose layers "
                        "are a form language's is taken as kind=form.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"style", QJsonObject{{"description", QStringLiteral("The style as JSON text or a JSON object (scoring 61D: an object was refused by a string type): {\"id\": \"...\", \"parent\": \"...\", \"about\": {...}, ...}.")}}},
                                  {"phrase", prop("string", QStringLiteral("The style as said: 'like Wright but with a flat roof', '七分现代三分中式'."))},
                                  {"id", prop("string", QStringLiteral("The id to keep it under (lower-case words with dashes)."))},
                                  {"name", prop("string", QStringLiteral("phrase: its English name."))},
                                  {"name_zh", prop("string", QStringLiteral("phrase: its Chinese name."))},
                                  {"to", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"document", "user"}},
                                                     {"description", "document (default), or user: saved to the user's styles as well."}}},
                                  {"save", prop("string", QStringLiteral("A document style's id: saved to the user's styles."))},
                                  {"remove", prop("string", QStringLiteral("A style's id to take away (from the document; to=user: from the saved ones)."))},
                                  {"list", prop("boolean", QStringLiteral("true: the document's and the saved styles."))},
                                  {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"arch", "form"}},
                                                       {"description", "Card 61D: arch (default) or form (a form language)."}}}}}}}};
    QJsonObject compare{
        {"name", "compare_styles"},
        {"description",
         QStringLiteral("Card 49F: the style comparison sheet: the same masses made into buildings in several styles, one tile a style side by "
                        "side, drawn in the diagram grammar (white masses, black lines), answered as a picture with each tile's style; the "
                        "user's window shows it too, to choose from. The buildings are not added to the model: make the chosen one with "
                        "ArchStyle Style=ID on the masses. ids=[...] the masses (closed solids; default the selection); styles=[ids, names, "
                        "the document's own, or base+other:weight mixes such as \"modernist+chinese-courtyard:0.3\"], at most 8 (default four "
                        "that read apart); detail=simple (default) | full | mass (card 59D: each style's mass itself, its curved or broken form "
                        "and 59A ops, tinted by its materials, before the building is made); view=axon | plan; export=/path/sheet.png|svg|pdf writes it "
                        "(Modeling). Read Only otherwise. Card 61D: kind=form compares form languages instead: the same shape (ids=[one solid], or "
                        "the selected solid, or shape=box|cylinder|blob|tube: card 61A's test shapes) made in each language (styles=[ids, names, "
                        "the document's own, or mixes \"streamline+biomechanical:0.3\"], at most 8), one tile each with style_fit and the gaps; "
                        "the user's Form language window shows them too; the results are not added to the model (make the chosen one with "
                        "intent op=form_style). Card 61E: on the test box with no export=, the library languages' ready-made pictures are "
                        "answered (each fresh for its language's JSON; nothing is run, the answer says so); live=true makes them now.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "The masses (default the selected solids)."}}},
                                  {"styles", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "The styles, one tile each (at most 8)."}}},
                                  {"detail", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"simple", "full", "mass"}}, {"description", "simple (default), full, or mass (the style's form itself)."}}},
                                  {"view", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"axon", "plan"}}, {"description", "axon (default) or plan."}}},
                                  {"export", prop("string", QStringLiteral("A whole path to write the sheet to (.png, .svg, .pdf)."))},
                                  {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"arch", "form"}}, {"description", "Card 61D: arch (default) or form (form languages on one shape)."}}},
                                  {"shape", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"selected", "box", "cylinder", "blob", "tube"}},
                                                        {"description", "kind=form: the shape (default: ids=, else the selected solid, else box)."}}},
                                  {"live", QJsonObject{{"type", "boolean"}, {"description", "Card 61E, kind=form: make every language now, even where its ready-made picture on the test box would answer."}}}}}}}};
    return {describe, find, write, compare};
}

std::optional<QJsonObject> call(const QString& name, const QJsonObject& a, const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (name == u"write_style") {
        if (!ask) return text(QStringLiteral("write_style needs Sophicfire's window (the style is kept in its document)."), true);
        QJsonObject req = a;
        req["cmd"] = QStringLiteral("style_write");
        // Card 61D: a style written with a form language's layers is a form language; a phrase only a form language reads too.
        if (!req.contains(QStringLiteral("kind"))) {
            const QJsonValue sv = a.value(QStringLiteral("style"));
            const std::string st2 = sv.isObject() ? QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact).toStdString() : sv.toString().toStdString();
            if (!st2.empty() && dn::style::kindOf(st2) == "form") req["kind"] = QStringLiteral("form");
            else if (st2.empty() && !a.value(QStringLiteral("phrase")).toString().isEmpty()) {
                const std::string ph = a.value(QStringLiteral("phrase")).toString().toStdString();
                // The form reading wins when it reads more of the words: a family said ("有机硬表面"), or more languages than
                // the architecture's reading has styles (its "organic" from 有机 alone).
                const st::Reading ar = st::readPhrase(ph);
                const dn::form::say::Reading fr = dn::form::say::read(ph);
                if (!fr.parts.empty() && (ar.empty() || !fr.family.empty() || fr.parts.size() > ar.parts.size())) req["kind"] = QStringLiteral("form");
            }
        }
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return text(QStringLiteral("write_style: ") + errorOf(r) + QStringLiteral(" Nothing was kept."), true);
        return text(r.value(QStringLiteral("text")).toString());
    }
    if (name == u"compare_styles") {
        if (!ask) return text(QStringLiteral("compare_styles needs Sophicfire's window (the masses are in its model)."), true);
        QJsonObject req = a;
        req["cmd"] = QStringLiteral("style_sheet");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return text(QStringLiteral("compare_styles: ") + errorOf(r), true);
        QJsonArray content{QJsonObject{{"type", "text"}, {"text", r.value(QStringLiteral("text")).toString()}}};
        if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
        return QJsonObject{{"content", content}};
    }
    if (name == u"describe_style") {
        syncOwn(ask);
        // Card 61A: form languages (kind=form), or a name only a form language has.
        if (auto r = describeForm(a)) return *r;
        // Card 49F: style= as a JSON object is taken as well as JSON text (a scoring agent passed an object and got the list)
        const QJsonValue sv = a.value(QStringLiteral("style"));
        const QString n = a.value(QStringLiteral("name")).toString().trimmed(),
                      own = sv.isObject() ? QString::fromUtf8(QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact)) : sv.toString().trimmed(),
                      mix = a.value(QStringLiteral("mix")).toString().trimmed();
        const bool asJson = a.value(QStringLiteral("format")).toString() == u"json";
        if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0)
            return text(QStringLiteral("The style format (data/arch_styles/schema.json). Write a JSON object with id, optionally parent (a style "
                                       "it inherits: write only what differs), and any of the layers; lengths in metres. Check it with "
                                       "describe_style style={...}; keep it in the document with write_style style={...}.\n\n") +
                        q(dn::json::write(st::schema(), 2)));
        if (n.isEmpty() && own.isEmpty() && mix.isEmpty()) {
            QString out = QStringLiteral("Architectural styles in the library (describe_style name=ID for one; find_styles to search; name=schema for the format):\n");
            for (const std::string& id : st::libraryIds()) {
                dn::json::Value s;
                std::string why;
                if (st::resolve(id, s, why)) out += QStringLiteral("- ") + q(st::oneLine(s)) + QLatin1Char('\n');
            }
            QString mine;
            for (st::Origin o : {st::Origin::Document, st::Origin::User})
                for (const std::string& id : st::ownStyleIds(o)) {
                    dn::json::Value s;
                    std::string why;
                    if (st::resolve(id, s, why))
                        mine += QStringLiteral("- ") + q(st::oneLine(s)) + (o == st::Origin::Document ? QStringLiteral("  [this document's]") : QStringLiteral("  [saved]")) + QLatin1Char('\n');
                }
            if (!mine.isEmpty()) out += QStringLiteral("\nThis document's and the user's own styles:\n") + mine;
            out += QStringLiteral("\nForm languages (kind=form: describe_style kind=form name=ID; FormStyle Style=ID):\n");
            for (const std::string& id : dn::style::forms().libraryIds()) {
                if (dn::paused::formStyleDomain(id)) continue;  // card FORMUSE
                dn::json::Value s;
                std::string why;
                if (dn::style::forms().resolve(id, s, why)) out += QStringLiteral("- [form] ") + q(dn::style::forms().oneLine(s)) + QLatin1Char('\n');
            }
            return text(out);
        }
        dn::json::Value s;
        std::string why;
        if (!st::resolve(own.isEmpty() ? n.toStdString() : own.toStdString(), s, why)) return text(QStringLiteral("describe_style: ") + q(why), true);
        if (!mix.isEmpty()) {
            st::Mix m;
            dn::json::Value mixed;
            if (!st::readMix(mix.toStdString(), m, why) || !st::mix(s, m, mixed, why)) return text(QStringLiteral("describe_style: ") + q(why), true);
            s = mixed;
        }
        if (asJson) return text(q(dn::json::write(s)));
        // Card 65G: what an AI models from (moves with their parameters, criteria and what moves them, type, materials,
        // differs) right under the style's name, then every layer as before.
        std::string body = st::describe(s);
        const size_t head = body.find("\n\n");
        const std::string prof = dn::arch::lookup::profile(s);
        body = head == std::string::npos ? prof + "\n" + body : body.substr(0, head + 1) + "\n" + prof + body.substr(head + 1);
        return text((own.isEmpty() ? QString() : QStringLiteral("The style is right.\n")) + q(body));
    }
    if (name == u"find_styles") {
        syncOwn(ask);
        const QString kind = a.value(QStringLiteral("kind")).toString().trimmed().toLower();
        // Card 61A: the form languages the words match (kind=form: only those).
        const auto formFound = dn::style::forms().find(a.value(QStringLiteral("query")).toString().toStdString(), a.value(QStringLiteral("period")).toString().toStdString(),
                                                        a.value(QStringLiteral("region")).toString().toStdString(),
                                                        a.value(QStringLiteral("architect")).toString().toStdString(), a.value(QStringLiteral("limit")).toInt(10));
        QString formLines;
        for (const auto& f : formFound)
            if (!dn::paused::formStyleDomain(f.id))  // card FORMUSE
                formLines += QStringLiteral("- [form] %1: %2 / %3 (%4) - %5\n").arg(q(f.id), q(f.name), q(f.nameZh), q(f.why), q(f.summary));
        // Card 61D: how the words say a form language (languages, shares, family, use; or what to ask).
        const std::string fq = a.value(QStringLiteral("query")).toString().toStdString();
        const dn::form::say::Reading fr = fq.empty() ? dn::form::say::Reading{} : dn::form::say::read(fq);
        const QString formRead = q(dn::form::say::readingText(fr, fq));
        if (kind == u"form") {
            if (!formRead.isEmpty()) return text(formRead + (formLines.isEmpty() ? QString() : QStringLiteral("\nForm languages matching the words:\n") + formLines));
            if (formLines.isEmpty())
                return text(QStringLiteral("No form language matches. Write one in the format (describe_style kind=form name=schema), with a parent close to it, and "
                                           "use it as JSON (FormStyle Style={...}, intent op=form_style style={...})."));
            return text(QStringLiteral("Form languages matching the words (kind=form; describe_style kind=form name=ID, FormStyle Style=ID, intent op=form_style):\n") + formLines);
        }
        if (kind != u"arch" && !formLines.isEmpty() && !a.value(QStringLiteral("query")).toString().trimmed().isEmpty())
            formLines.prepend(QStringLiteral("\nForm languages matching the words (kind=form):\n"));
        else
            formLines.clear();
        if (kind != u"arch" && !fr.parts.empty()) formLines.prepend(QStringLiteral("\n(kind=form) ") + formRead);
        const std::string query = a.value(QStringLiteral("query")).toString().toStdString();
        // Card 65G: by a move, a plan type or a material (move=, typology=, material=); a query that only asks which
        // styles use a move ("which styles use a fine-stick lattice", "哪些风格用细杆格栅") is read as move=.
        namespace lk = dn::arch::lookup;
        lk::Query lq;
        lq.move = a.value(QStringLiteral("move")).toString().trimmed().toStdString();
        lq.typology = a.value(QStringLiteral("typology")).toString().trimmed().toStdString();
        lq.material = a.value(QStringLiteral("material")).toString().trimmed().toStdString();
        if (a.contains(QStringLiteral("limit"))) lq.limit = std::max(1, a.value(QStringLiteral("limit")).toInt(40));
        std::string queryMove, queryRest;
        if (!query.empty() && lq.move.empty()) queryMove = lk::moveIn(query, &queryRest);
        const bool onlyAMove = !queryMove.empty() && lk::onlyAsks(queryRest);
        if (!lq.move.empty() || !lq.typology.empty() || !lq.material.empty() || onlyAMove) {
            if (onlyAMove) lq.move = queryMove;
            std::vector<lk::Use> used;
            std::string why;
            if (!lk::find(lq, used, why)) return text(QStringLiteral("find_styles: ") + q(why) + QLatin1Char('.'), true);
            QString out = q(lk::findText(lq, used));
            if (!onlyAMove && !query.empty()) {
                QStringList keep;
                for (const auto& f : st::find(query, {}, {}, {}, 200))
                    for (const auto& u : used)
                        if (u.id == f.id) keep << QStringLiteral("- %1 (%2)").arg(q(f.id), q(f.why));
                out += QStringLiteral("\nOf these, matching the words \"%1\":\n").arg(q(query)) +
                       (keep.isEmpty() ? QStringLiteral("(none)") : keep.join(QLatin1Char('\n'))) + QLatin1Char('\n');
            }
            return text(out);
        }
        // Card 49F: how the words say a style first.
        const st::Reading reading = st::readPhrase(query);
        const QString read = q(st::readingText(reading, query));
        const auto found = st::find(query, a.value(QStringLiteral("period")).toString().toStdString(), a.value(QStringLiteral("region")).toString().toStdString(),
                                    a.value(QStringLiteral("architect")).toString().toStdString(), a.value(QStringLiteral("limit")).toInt(10));
        if (found.empty() && read.isEmpty() && !formLines.isEmpty()) return text(formLines.mid(1));
        if (found.empty() && read.isEmpty())
            return text(QStringLiteral("No style matches. Write the style yourself in the format (describe_style name=schema), with a parent close to "
                                       "it (find_styles by its manner: 'flat roof white pilotis'), and keep it with write_style style={...}."));
        // Card 58G (item 29): a form language the words name better than any architectural style ("brutalist hard
        // surface") comes first, said as one.
        const dn::style::Found* topForm = nullptr;
        for (const auto& f : formFound)
            if (!dn::paused::formStyleDomain(f.id)) {
                topForm = &f;
                break;
            }
        bool formFirst = false;
        if (topForm && !formLines.isEmpty() && kind != u"arch") {
            std::string slug = query;
            for (char& c : slug) c = c == ' ' || c == '_' ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
            formFirst = topForm->id == slug || found.empty() || topForm->score >= found.front().score;
        }
        QString out = read.isEmpty() ? QString() : read + QStringLiteral("\nStyles matching the words:\n");
        if (formFirst) {
            const auto& f = *topForm;
            out = QStringLiteral("The words name a form language more than an architectural style: %1 (%2 / %3), kind=form: FormStyle Style=%1, "
                                 "intent op=form_style, describe_style kind=form name=%1. The architectural styles they also match:\n\n")
                      .arg(q(f.id), q(f.name), q(f.nameZh)) +
                  out;
        }
        for (const auto& f : found)
            out += QStringLiteral("- %1: %2 / %3 (%4) - %5\n").arg(q(f.id), q(f.name), q(f.nameZh), q(f.why), q(f.summary));
        // Card 65G: the words name a move as well: which styles use it, in one line.
        if (!queryMove.empty()) {
            std::vector<lk::Use> used;
            std::string why;
            lk::Query mq;
            mq.move = queryMove;
            mq.limit = 12;
            if (lk::find(mq, used, why) && !used.empty()) {
                QStringList ids;
                for (const auto& u : used) ids << q(u.id);
                out += QStringLiteral("\nThe words name the move %1; styles that use it: %2 (find_styles move=%1 says how each uses it).\n").arg(q(queryMove), ids.join(QStringLiteral(", ")));
            }
        }
        return text(out + formLines);
    }
    return std::nullopt;
}

}  // namespace dnmcp::styles

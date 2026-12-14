// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50A: describe_component (McpComponents.h).
#include "McpComponents.h"

#include "core/arch/ComponentType.h"
#include "core/arch/PlacementIntent.h"  // card 50D
#include "core/nodes/Json.h"

namespace dnmcp::components {

namespace comp = dn::component;

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject text(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString q(const std::string& s) { return QString::fromStdString(s); }

}  // namespace

QJsonArray tools()
{
    QJsonObject describe{
        {"name", "describe_component"},
        {"description",
         QStringLiteral("Component types: windows, doors, openings, frames, louvres, grilles, screens and stairs as data (data/arch_components). "
                        "No name: the list, grouped by kind (kind= picks one). name=ID: one type's parameters (defaults in millimetres; * an "
                        "instance may set it), its recipe (which modelling function makes it, and with what) and which commands use it. "
                        "name=schema: the format, to write a type of your own; type={...} checks one you wrote (each mistake named with "
                        "what may go there). format=json gives the type as written. The document's own types (edited or duplicated with "
                        "ComponentType) are read with run_command 'ComponentType Describe=ID'; 'ComponentType Edit=ID Key=Value' changes "
                        "one in the document and makes every door and window using it again. Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"name", prop("string", QStringLiteral("A type's id (arch-window, sketch-louvre, stair-spiral ...), or schema."))},
                                  {"kind", prop("string", QStringLiteral("Only this kind in the list: window, door, opening, frame, louvre, grille, screen, stair."))},
                                  {"type", prop("string", QStringLiteral("A type written as JSON text, to check."))},
                                  {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"text", "json"}}, {"description", "text (default) or json."}}}}}}}};
    return {describe};
}

std::optional<QJsonObject> call(const QString& name, const QJsonObject& a, const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (name != u"describe_component") return std::nullopt;
    const QString n = a.value(QStringLiteral("name")).toString().trimmed(), own = a.value(QStringLiteral("type")).toString().trimmed(),
                  kind = a.value(QStringLiteral("kind")).toString().trimmed().toLower();
    // Card 50D: the window answers with the document (its own and edited types, users, where it sits, placeable).
    if (ask && own.isEmpty() && n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) != 0) {
        const QJsonObject r = ask({{"cmd", "component"}, {"name", n}, {"kind", kind}, {"format", a.value(QStringLiteral("format")).toString()}});
        if (r.value(QStringLiteral("ok")).toBool()) return text(r.value(QStringLiteral("text")).toString(), r.value(QStringLiteral("error")).toBool());
    }
    const bool asJson = a.value(QStringLiteral("format")).toString() == u"json";
    if (n.compare(QStringLiteral("schema"), Qt::CaseInsensitive) == 0)
        return text(QStringLiteral("The component type format (data/arch_components/schema.json): a JSON object with id, kind, name, name_zh, "
                                   "describe, params (key -> {type, default, ...}; lengths in millimetres), instance (keys an instance may set) "
                                   "and recipe {builder, args}: each of the builder's arguments a parameter (\"$key\") or a fixed value. "
                                   "Check it with describe_component type={...}.\n\n") +
                    q(dn::json::write(comp::schema(), 2)));
    if (!own.isEmpty()) {
        std::string why;
        auto v = dn::json::parse(own.toStdString(), &why);
        if (!v) return text(QStringLiteral("describe_component: not JSON: ") + q(why), true);
        comp::Type t;
        if (!comp::read(*v, t, why)) return text(QStringLiteral("describe_component: the type has mistakes:\n") + q(why), true);
        return text(QStringLiteral("The type is right.\n\n") + q(comp::describe(t, nullptr)));
    }
    if (n.isEmpty()) {
        QString out = QStringLiteral("Component types in the library (describe_component name=ID for one; name=schema for the format):\n");
        std::string last;
        for (const std::string& id : comp::libraryIds()) {
            const comp::TypePtr t = comp::library(id);
            if (!t || (!kind.isEmpty() && q(t->kind) != kind)) continue;
            if (t->kind != last) out += QStringLiteral("%1:\n").arg(q(t->kind)), last = t->kind;
            out += QStringLiteral("- ") + q(comp::oneLine(*t)) + QLatin1Char('\n');
        }
        return text(out);
    }
    std::string why;
    const comp::TypePtr t = comp::find(nullptr, n.toStdString(), &why);
    if (!t) return text(QStringLiteral("describe_component: ") + q(why), true);
    if (asJson) return text(q(dn::json::write(t->json, 2)));
    return text(q(comp::describe(*t, nullptr)));
}

// ---- card 50D ----------------------------------------------------------------------------------------------------------
QJsonObject windowAnswer(const dn::Document& doc, const QJsonObject& req)
{
    bool error = false;
    const std::string s = dn::place::say::describe(doc, req.value(QStringLiteral("name")).toString().trimmed().toStdString(),
                                                   req.value(QStringLiteral("kind")).toString().trimmed().toLower().toStdString(),
                                                   req.value(QStringLiteral("format")).toString() == u"json", error);
    return {{"ok", true}, {"text", q(s)}, {"error", error}};
}

QJsonObject intentProperties()
{
    auto ref = [](const QString& d) { return QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}}, {"description", d}}; };
    auto choice = [](QJsonArray values, const QString& d) { return QJsonObject{{"type", "string"}, {"enum", values}, {"description", d}}; };
    return QJsonObject{
        {"say", prop("string", QStringLiteral("openings: where the doors / windows go, as said (English or Chinese): \"third floor, south facade, 1.2 m from "
                                              "the left corner, full-height window A\", \"one every 3.6 m along this curved wall\", \"two skylights on "
                                              "the roof\", \"三层南立面，离左角 1.2 米，落地窗 A\". Arguments beside it win. mass (card 59E-2): the mass as said: \"a tower twisted 30 "
                                              "degrees\", \"a walkable sloped roof\", \"flowing like Hadid\", \"像素堆叠的住宅\", \"make it a building\"."))},
        {"host", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}}}},
                             {"description", QStringLiteral("openings: the object they go on (id or name); default the one selected, or the only closed solid. "
                                                            "mass: the footprints (closed curves or solids) or, building only, the masses: an id, a name or a list.")}}},
        {"component", prop("string", QStringLiteral("openings: the component type (id, alias or name: describe_component lists them)."))},
        {"placement", choice({"facade", "plan", "point"}, QStringLiteral("openings: on the facade (default), in plan (skylights) or at a point (at=)."))},
        {"storey", ref(QStringLiteral("openings: which storey (1 the ground floor; \"top\"); the 35A levels, else storey_height= apart."))},
        {"level", ref(QStringLiteral("openings: a 35A level's name (or a storey number)."))},
        {"storey_height", prop("number", QStringLiteral("openings: the storeys' height where the model has no levels (default 3000 mm)."))},
        {"side", choice({"N", "S", "E", "W", "NE", "SE", "SW", "NW"}, QStringLiteral("openings: the facade looking this way."))},
        {"corner", ref(QStringLiteral("openings: \"left\" (default) or \"right\": the facade's corner from_corner= is measured from; or a corner's number (S "
                                      "from it, as PlaceComponent Corner=)."))},
        {"from_corner", prop("number", QStringLiteral("openings: from the corner to the near edge (measure=\"middle\": to the middle)."))},
        {"measure", choice({"edge", "middle"}, QStringLiteral("openings: from_corner= to the near edge (default) or to the middle."))},
        {"spacing", prop("number", QStringLiteral("openings: one each this far along the facade (centred, or from from_corner=)."))},
        {"count", prop("integer", QStringLiteral("openings: how many."))},
        {"s", prop("number", QStringLiteral("openings: S itself (from corner=, along the section)."))},
        {"z", prop("number", QStringLiteral("openings: Z itself (its bottom above the level or the host's base)."))},
        {"sill", prop("number", QStringLiteral("openings: its bottom above its storey's floor (default the type's, 900; doors and full-height 0)."))},
        {"x", prop("number", QStringLiteral("openings (plan): its middle's x."))},
        {"y", prop("number", QStringLiteral("openings (plan): its middle's y."))},
        {"width", prop("number", QStringLiteral("openings: its width."))},
        {"height", prop("number", QStringLiteral("openings: its height. mass: the mass's height (default the words', a tower's 90 m, else 30 m)."))},
        {"panel", choice({"flat", "follow"}, QStringLiteral("openings: a flat panel (default) or one that bends with a curved facade."))},
        {"depth", prop("number", QStringLiteral("openings: how deep the opening is cut (default through a host up to 1 m thick)."))},
        {"piece", prop("integer", QStringLiteral("openings: which piece of the section (two towers, a courtyard)."))},
        {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("openings (placement=point): a point on or near the host. mass: the size= rectangle's corner [x, y].")}}},
    };
}

QString hintForQuery(const QString& query)
{
    const QString q = query.toLower();
    bool hit = false;
    for (const char* w : {"window", "door", "skylight", "rooflight", "opening", "component", "placement", "place a", "facade", "curtain wall",
                          "窗", "门", "天窗", "构件", "落位", "开洞", "立面", "幕墙"})
        hit = hit || q.contains(QString::fromUtf8(w));
    if (!hit) return {};
    return QStringLiteral(
        "Doors, windows and skylights are component types (describe_component lists them: kind, family, aliases; name=ID one "
        "type's parameters, where it sits in the library and whether it can be placed). Say where they go the way an architect "
        "does, in English or Chinese, with intent op=openings: say=\"third floor, south facade, 1.2 m from the left corner, "
        "full-height window A\", \"one every 3.6 m along this curved wall\", \"two skylights on the roof\" (or storey= side= "
        "from_corner= spacing= count= component=); a choice it cannot make is asked back with candidates, a placement that "
        "does not fit is refused with the nearest that fits. Placed components follow their host; read_building "
        "include=[\"components\"] reads every door and window (type, host, S / Z) and each type's window-to-wall ratio. "
        "get_guide topic=components has the words.\n\n");
}

const char* const kInstructions =
    "\n\nComponents (cards 50A-50D): doors, windows and skylights are component types (describe_component); intent op=openings puts "
    "them on a host as said (\"third floor, south facade, 1.2 m from the left corner, window A\", \"one every 3.6 m along this "
    "curved wall\", \"two skylights on the roof\"; Chinese too), asks back when the words leave a choice open, and refuses with "
    "the nearest that fits; they follow the host when it changes; ComponentType Edit= changes a type and every one using it; "
    "read_building include=[\"components\"] reads them back with each type's window-to-wall ratio. get_guide topic=components.";

}  // namespace dnmcp::components

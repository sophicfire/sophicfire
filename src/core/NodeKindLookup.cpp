// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44F: the node kinds AI clients look for most, by task, and the concept words naming one kind (NodeKindLookup.h).
#include "core/NodeKindLookup.h"

#include <cctype>

#include "core/nodes/NodeKinds.h"

namespace dn {

const std::vector<KindLookupRow>& kindLookupTable()
{
    static const std::vector<KindLookupRow> t = {
        {"Inputs and numbers", {"slider", "number", "integer", "boolean", "text", "panel", "input.valuelist", "list.series", "list.range", "math.random", "expression"}},
        {"Arithmetic and logic", {"math.add", "math.subtract", "math.multiply", "math.divide", "math.remap", "math.bounds", "maths.larger", "maths.smaller", "logic.equal", "maths.evaluate"}},
        {"Points and vectors", {"point", "vector", "vec.deconstruct", "vec.2pt", "vec.x", "vec.y", "vec.z", "vec.unit", "vec.amplitude", "vec.cross", "vec.dot", "vec.length", "vec.distance", "vec.mid", "vec.average", "vec.add"}},
        {"Planes", {"plane", "vec.plane.xy", "vec.plane.xz", "vec.plane.yz", "pl.3pt", "pl.origin", "pl.offset", "pl.rotate", "vec.plane.deconstruct"}},
        {"Curves", {"crv.line", "crv.line.dir", "curve.rect", "crv.circle", "curve.polygon", "crv.polyline", "crv.interp", "crv.offset", "crv.join", "crv.ends", "crv.length"}},
        {"Along curves", {"crv.divide", "crv.divide.length", "crv.eval", "crv.eval.length", "crv.closest", "crv.domain"}},
        {"Surfaces and solids", {"sf.extrude", "sf.loft", "sf.pipe", "sf.sweep1", "sf.sweep2", "sf.center_box", "sf.box_rect", "sf.cap", "srf.plane", "sf.four_point", "sf.boundary", "x.solid_union", "x.solid_difference", "x.contour"}},
        {"On surfaces", {"srf.divide", "srf.eval", "srf.closest", "srf.area", "srf.volume", "srf.bbox", "srf.deconstruct"}},
        {"Transforms and arrays", {"xf.move", "xf.rotate", "xf.scale", "xf.mirror", "xf.orient", "xf.array.linear", "xf.array.polar", "xform.array.rect"}},
        {"Lists and trees", {"list.item", "list.length", "list.reverse", "list.shift", "list.sort", "list.cull.pattern", "list.cull.index", "list.dispatch", "list.weave", "tree.merge", "tree.flatten", "tree.graft"}},
        {"Meshes", {"mesh.box", "mesh.join", "mesh.weld", "mesh.offset", "mesh.thicken", "mesh.smooth"}},
        {"From the model", {"model.pick"}},
        {"Picking points (no bake)", {"pt.pick", "pt.pick.region"}},  // card NPICK
    };
    return t;
}

const std::vector<std::pair<const char*, const char*>>& kindConcepts()
{
    static const std::vector<std::pair<const char*, const char*>> c = {
        {"construct plane", "plane"},          {"plane from origin", "plane"},       {"xy plane", "vec.plane.xy"},
        {"xz plane", "vec.plane.xz"},          {"yz plane", "vec.plane.yz"},         {"plane 3 points", "pl.3pt"},
        {"construct point", "point"},          {"point xyz", "point"},               {"construct vector", "vector"},
        {"vector xyz", "vector"},              {"deconstruct point", "vec.deconstruct"}, {"deconstruct vector", "vec.deconstruct"},
        {"cross product", "vec.cross"},        {"dot product", "vec.dot"},           {"unit x", "vec.x"},
        {"unit y", "vec.y"},                   {"unit z", "vec.z"},                  {"unit vector", "vec.unit"},
        {"set length", "vec.amplitude"},       {"amplitude", "vec.amplitude"},       {"vector 2pt", "vec.2pt"},
        {"vector from points", "vec.2pt"},     {"mid point", "vec.mid"},             {"distance", "vec.distance"},
        {"rectangle", "curve.rect"},           {"circle", "crv.circle"},             {"line", "crv.line"},
        {"line sdl", "crv.line.dir"},          {"polygon", "curve.polygon"},         {"polyline", "crv.polyline"},
        {"interpolate curve", "crv.interp"},   {"divide curve", "crv.divide"},       {"divide length", "crv.divide.length"},
        {"evaluate curve", "crv.eval"},        {"curve length", "crv.length"},       {"offset curve", "crv.offset"},
        {"join curves", "crv.join"},           {"end points", "crv.ends"},           {"extrude", "sf.extrude"},
        {"loft", "sf.loft"},                   {"pipe", "sf.pipe"},                  {"sweep", "sf.sweep1"},
        {"box", "sf.center_box"},              {"center box", "sf.center_box"},      {"box rectangle", "sf.box_rect"},
        {"cap holes", "sf.cap"},               {"solid union", "x.solid_union"},     {"boolean union", "x.solid_union"},
        {"solid difference", "x.solid_difference"}, {"boolean difference", "x.solid_difference"}, {"contour", "x.contour"},
        {"divide surface", "srf.divide"},      {"evaluate surface", "srf.eval"},     {"area", "srf.area"},
        {"volume", "srf.volume"},              {"bounding box", "srf.bbox"},         {"move", "xf.move"},
        {"rotate", "xf.rotate"},               {"scale", "xf.scale"},                {"mirror", "xf.mirror"},
        {"orient", "xf.orient"},               {"linear array", "xf.array.linear"},  {"polar array", "xf.array.polar"},
        {"rectangular array", "xform.array.rect"}, {"number slider", "slider"},      {"slider", "slider"},
        {"toggle", "boolean"},                 {"value list", "input.valuelist"},    {"series", "list.series"},
        {"range", "list.range"},               {"random", "math.random"},            {"remap", "math.remap"},
        {"remap numbers", "math.remap"},       {"addition", "math.add"},             {"subtraction", "math.subtract"},
        {"multiplication", "math.multiply"},   {"division", "math.divide"},          {"list item", "list.item"},
        {"list length", "list.length"},        {"reverse list", "list.reverse"},     {"shift list", "list.shift"},
        {"sort list", "list.sort"},            {"cull pattern", "list.cull.pattern"}, {"cull index", "list.cull.index"},
        {"dispatch", "list.dispatch"},         {"weave", "list.weave"},              {"merge", "tree.merge"},
        {"flatten", "tree.flatten"},           {"graft", "tree.graft"},              {"panel", "panel"},
        {"four point surface", "sf.four_point"}, {"4 point surface", "sf.four_point"}, {"surface from corners", "sf.four_point"},  // card NODEGAP
        {"corner surface", "sf.four_point"},   {"boundary surface", "sf.boundary"},  {"plane through 3 points", "pl.3pt"},
        {"plane through three points", "pl.3pt"}, {"three point plane", "pl.3pt"}, {"3 point plane", "pl.3pt"},
        {"planarize panels", "panel.planarize"}, {"flat panels", "panel.planarize"}, {"make panels flat", "panel.planarize"},  // card NODEGAP2
        {"planar hexagons", "panel.planarize"}, {"mesh pyramid", "mesh.pyramid"}, {"pyramid mesh", "mesh.pyramid"},
        {"pick points", "pt.pick"},            {"points by region", "pt.pick.region"}, {"ground points", "pt.pick.region"},  // card NPICK
    };
    return c;
}

namespace {
std::string norm(const std::string& s)
{
    std::string out;
    bool space = false;
    for (char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isspace(c) || c == '-' || c == '_') {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += char(std::tolower(c));
    }
    return out;
}
}  // namespace

std::string kindForConcept(const std::string& phrase)
{
    const std::string p = norm(phrase);
    if (p.empty()) return {};
    for (const auto& [words, key] : kindConcepts())
        if (p == words) return key;
    // A plural ("rectangles", "cross products") names the same kind.
    if (p.size() > 2 && p.back() == 's')
        for (const auto& [words, key] : kindConcepts())
            if (p.substr(0, p.size() - 1) == words) return key;
    return {};
}

std::string kindLookupText()
{
    std::string s = "## Common node kinds (by task)\n\nAdd them with nodes op=add kind=KEY (or build); describe_node KEY gives a kind's "
                    "ports and example. nodes_kinds query=\"words\" finds others.\n\n";
    for (const KindLookupRow& r : kindLookupTable()) {
        s += "- " + std::string(r.task) + ": ";
        bool first = true;
        for (const char* k : r.kinds) {
            const nodes::NodeKind* kind = nodes::findKind(k);
            s += (first ? "" : ", ") + std::string(k) + (kind ? " (" + kind->name + ")" : std::string());
            first = false;
        }
        s += "\n";
    }
    s += "\nConcept words that name one kind exactly (nodes_kinds puts it first): ";
    bool first = true;
    for (const auto& [words, key] : kindConcepts()) {
        s += (first ? "" : "; ") + std::string(words) + " = " + key;
        first = false;
    }
    return s + ".\n";
}

}  // namespace dn

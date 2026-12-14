// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74A: the design-moves library (DesignMoves.h). The entries are data/design_moves/*.json built in as text
// (generated/core/DesignMovesData.inc, CMakeLists.txt); the format is data/design_moves/schema.json. The executor is
// described here, never changed: the parameters each library op reads (StyleMoves*.cpp) with the range it clamps them to.
#include "core/arch/DesignMoves.h"
#include "core/SameRandom.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <random>
#include <sstream>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/StyleMoves.h"
#include "opennurbs.h"

namespace dn::arch::design_moves {

namespace st = dn::arch::style;
namespace mv = dn::arch::moves;
namespace bld = dn::arch::building;

namespace {

struct EntryText {
    const char* name;
    const char* text;
};
const EntryText kTexts[] = {
#include "core/DesignMovesData.inc"
};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string squash(const std::string& s)
{
    std::string out;
    for (char c : s)
        if (c != '_' && c != '-' && c != '.') out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return b;
}

size_t editDistance(const std::string& a, const std::string& b)
{
    std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1));
    for (size_t i = 0; i <= a.size(); ++i) d[i][0] = i;
    for (size_t j = 0; j <= b.size(); ++j) d[0][j] = j;
    for (size_t i = 1; i <= a.size(); ++i)
        for (size_t j = 1; j <= b.size(); ++j) {
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    return d[a.size()][b.size()];
}

std::string nearest(const std::string& k, const std::vector<std::string>& names)
{
    std::string best;
    size_t bestD = std::max<size_t>(3, k.size() / 3 + 1);
    for (const auto& n : names) {
        const size_t d = editDistance(squash(k), squash(n));
        if (d < bestD) bestD = d, best = n;
    }
    return best;
}

std::string listOf(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}

std::string didYouMean(const std::string& k, const std::vector<std::string>& names)
{
    const std::string n = nearest(k, names);
    return n.empty() ? std::string() : " (did you mean " + n + "?)";
}

std::vector<std::string> stringsOf(const Json* a)
{
    std::vector<std::string> out;
    if (a && a->isArray())
        for (const auto& x : a->items)
            if (x.isString()) out.push_back(x.s);
    return out;
}

std::vector<std::string> fieldNames(const Json& spec)
{
    std::vector<std::string> out;
    for (const auto& [k, v] : spec.fields)
        if (!k.empty() && k[0] != '_') out.push_back(k);
    return out;
}

bool hasChinese(const std::string& s)
{
    for (size_t i = 0; i + 2 < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0xE4 && c <= 0xE9) return true;  // UTF-8 lead bytes of the common CJK block
    }
    return false;
}

bool hasLatin(const std::string& s)
{
    int n = 0;
    for (char c : s)
        if (std::isalpha(static_cast<unsigned char>(c))) ++n;
    return n >= 3;
}

// ---- the executor's parameters (read from StyleMoves.cpp, StyleMovesWalls.cpp, StyleMovesRoof.cpp: the key each move
// asks for and the range its value() / metres() clamps to; words from its word() comparisons)

Param N(const char* k, double lo, double hi) { return {k, "number", lo, hi, {}}; }
Param I(const char* k, double lo, double hi) { return {k, "integer", lo, hi, {}}; }
Param W(const char* k, std::vector<std::string> words = {}) { return {k, "word", 0, 0, std::move(words)}; }
Param B(const char* k) { return {k, "bool", 0, 0, {}}; }
Param L(const char* k, double lo, double hi) { return {k, "list", lo, hi, {}}; }
Param O(const char* k) { return {k, "object", 0, 0, {}}; }
Param SEED() { return {"seed", "integer", 0, 1e6, {}}; }
Param ON() { return W("on"); }
Param LEVELS() { return W("levels"); }
// Card 74C2: the facade region the facade ops share (StyleMovesRegion.h): region {x, y, on, bays, widths, mark};
// bays (every | alternate | a pattern "A B B" | a list of bay numbers), widths (metres: one or a list), mark (the
// pattern's letter treated), each also on the step itself.
Param BAYS() { return {"bays", "bays", 0, 0, {}}; }
Param WIDTHS() { return {"widths", "widths", 0.6, 30, {}}; }
Param MARK() { return W("mark"); }
Param REGION() { return O("region"); }
std::vector<Param> R(std::vector<Param> v)
{
    for (const Param& p : {REGION(), BAYS(), WIDTHS(), MARK()}) v.push_back(p);
    return v;
}

const std::map<std::string, std::vector<Param>>& paramTable()
{
    static const std::map<std::string, std::vector<Param>> T = {
        // mass and plan
        {"stacked_cantilevers", {W("mode", {"shift", "cross", "turn"}), I("every", 1, 20), N("shift", 0, 30), N("angle", 1, 45)}},
        {"cut_corner", {N("size", 0.05, 0.45), W("corner"), LEVELS()}},
        {"pierced_void", {N("width", 0.05, 0.7), N("position", -0.8, 0.8), N("back", 0.08, 0.9), LEVELS()}},
        {"pilotis", {I("storeys", 1, 3), N("depth", 0.5, 8)}},
        {"terraces", {I("every", 1, 20), I("count", 1, 12), N("depth", 0.5, 12), ON()}},
        {"twist", {N("angle", -180, 180), W("per", {"total", "storey"}), W("mode", {"true", "stepped"})}},
        {"composition", {W("mode", {"major_minor", "juxtaposed", "interlocking", "centre_wings"}), N("share", 0.1, 0.8), I("storeys", 1, 200), N("shift", -30, 30), N("depth", 0, 30)}},
        {"fan_plan", {N("angle", 20, 150), N("inner", 0.1, 0.9), W("toward", {"n", "s", "e", "w"}), LEVELS()}},
        {"courtyard", {N("size", 0, 0.85), N("ring", 0, 30), LEVELS()}},
        {"atrium", {N("size", 0, 0.85), N("ring", 0, 30), LEVELS()}},
        {"cloister", {N("size", 0, 0.85), N("ring", 0, 30), N("gallery", 1.5, 5), N("spacing", 2, 8), N("column", 0.15, 0.8), LEVELS()}},
        {"arcade", {ON(), N("depth", 1.5, 6), N("spacing", 2.5, 8), B("arch")}},
        {"service_towers", {W("placement", {"corners", "ends", "sides"}), I("count", 1, 8), N("size", 2, 8), N("rise", 0, 15)}},
        // walls
        {"wall_plates", {W("mode", {"extend", "freestanding"}), N("thickness", 0.15, 1), N("beyond", 1, 15), N("height", 0.3, 1.5), I("count", 1, 6), N("offset", 1, 12), ON()}},
        {"light_slits", R({W("mode", {"vertical", "horizontal", "corner", "slash"}), N("wall", 0.2, 1.2), N("width", 0.05, 0.6), I("count", 0, 12), N("angle", 10, 60), N("reveal", 0, 1), SEED(), ON(), LEVELS()})},
        {"deep_openings", R({N("wall", 0.4, 1.5), W("shape", {"tall", "square", "wide"}), N("size", 0.6, 4), N("spacing", 2, 12), N("reveal", 0, 1), W("rhythm", {"regular", "random"}), SEED(), ON(), LEVELS()})},
        {"big_holes", {W("shape", {"round", "square", "mixed"}), N("offset", 1, 6), N("thickness", 0.3, 1.2), N("size", 1.5, 12), ON(), LEVELS()}},
        {"undulating_wall", R({N("amplitude", 0.3, 4), N("wall", 0.2, 0.6), N("waves", 1, 8), L("span", 0, 1), ON(), LEVELS()})},
        {"long_window", R({N("wall", 0.2, 1.2), N("width", 0.3, 0.95), N("height", 0.3, 2.5), W("at"), B("stagger"), N("reveal", 0, 1), SEED(), ON(), LEVELS()})},
        {"scattered_openings", R({N("wall", 0.2, 1), N("density", 0.5, 8), L("sizes", 0.1, 12), N("reveal", 0, 1), SEED(), ON(), LEVELS()})},
        {"recess_loggia", {N("width", 1.2, 20), N("depth", 0.6, 4), N("position", -1, 1), ON(), LEVELS()}},
        {"gable_walls", {W("shape", {"stepped", "curved", "wok"}), N("rise", 0.5, 4), N("thickness", 0.2, 0.8), ON()}},
        // skins
        {"stick_lattice", R({W("orientation", {"vertical", "horizontal", "crossed", "random"}), N("size", 0.03, 0.3), N("offset", 0.1, 2), N("spacing", 0.1, 1.5), N("depth", 0.03, 0.6), SEED(), O("shutters"), B("roof"), B("frame"), ON(), LEVELS()})},
        {"louvres", R({W("orientation", {"horizontal", "vertical", "eggcrate"}), N("depth", 0.1, 2), N("offset", 0, 1.5), N("thickness", 0.02, 0.4), I("count", 1, 8), N("spacing", 0.3, 4), ON(), LEVELS()})},
        {"perforated_panels", R({N("hole", 0.1, 1), N("spacing", 0.2, 2), N("panel", 1, 6), N("offset", 0.1, 1.5), N("thickness", 0.02, 0.2), W("shape", {"round", "square"}), SEED(), N("vary", 0, 1), ON(), LEVELS()})},
        {"double_skin", R({N("offset", 0.4, 2), N("module", 0.9, 4), B("walkways"), ON(), LEVELS()})},
        {"brick_bond", R({W("bond", {"stretcher", "header", "decorative"}), N("cell", 0.2, 1), N("offset", 0.1, 1.5), N("course", 0.2, 1), ON(), LEVELS()})},
        {"tile_wall", R({N("density", 0.5, 6), N("spacing", 0.06, 0.3), L("sizes", 0.1, 12), SEED(), ON(), LEVELS()})},
        {"vertical_ribs", R({W("mode", {"fins", "buttress"}), N("spacing", 0.6, 8), N("depth", 0.1, 3), N("width", 0.05, 1.2), B("frame"), ON(), LEVELS()})},
        {"layered_courses", R({L("spacings", 0.01, 2), N("depth", 0.01, 0.1), SEED(), ON(), LEVELS()})},
        {"formwork_grid", {L("panel_size", 0.3, 8), I("count", 1, 6), B("joints"), B("ties"), ON(), LEVELS()}},
        {"floor_ledges", {N("depth", 0.3, 4), N("thickness", 0.1, 0.6), W("ends", {"run", "flush"}), W("rail", {"none", "solid", "bars"}), N("rail_height", 0.6, 1.6), ON(), LEVELS()}},
        {"awnings", {W("colours"), W("palette"), W("by", {"unit", "bay", "random"}), W("drop"), N("pair_sync", 0, 1), SEED(), I("panels", 1, 6), N("tilt", 0, 40), N("depth", 0.3, 4), N("rail_height", 0, 1.6), N("width", 1.5, 15), ON(), LEVELS()}},
        // roofs
        {"folded_roof", {I("folds", 2, 12), N("rise", 0.5, 8), N("overhang", 0, 3), N("thickness", 0.1, 0.8), N("skew", 0, 0.8), W("axis", {"long", "short"})}},
        {"deep_eaves", {N("depth", 0.5, 6), N("thickness", 0.08, 0.6), W("at", {"roof", "storeys"}), LEVELS()}},
        // card 74C7: a column forest (StyleMovesColumns.cpp)
        {"column_forest", {W("kind", {"straight", "flared", "umbrella", "branching", "arched"}), N("bay", 3, 40), O("grid"), I("rows", 0, 20), I("cols", 0, 40), N("shaft", 0.15, 2),
                           W("shape", {"round", "square"}), N("capital", 0.1, 1), N("capital_depth", 0.3, 15), N("rise", 0.3, 15), N("thickness", 0.05, 1), N("gap", 0, 4),
                           I("branches", 3, 6), N("rib", 0.1, 2), B("pointed"), N("overhang", 0, 10), W("levels", {"all", "ground"}), W("floors", {"drop", "keep"})}},
        {"thin_roof_slab", {N("overhang", 0.5, 8), N("thickness", 0.1, 0.6), N("spacing", 2, 12), N("column", 0.08, 0.5), N("lift", 0, 3)}},
        {"sawtooth_roof", {W("toward", {"n", "s", "e", "w"}), N("rise", 0.8, 5), I("teeth", 0, 20), N("spacing", 2, 12)}},
        // card 74C6: the roof as a shape of its own
        {"roof_plane", {W("profile", {"flat", "sag", "dish", "flare", "butterfly"}), N("turn", -60, 60), N("rise", 0, 15), W("toward"), N("cantilever", 0, 15), N("overhang", 0, 8),
                        N("thickness", 0.05, 1.5), N("taper", 0, 0.9), N("sag", 0, 6), N("pitch", 2, 30), N("upturn", 0, 10), W("from", {"spine", "edge"}), N("lift", 0, 6),
                        W("support", {"walls", "posts", "centre_column", "edge"}), N("spacing", 2, 15), N("column", 0.08, 1.5), W("axis", {"long", "short"})}},
        {"wavy_roof", {W("profile", {"wave", "arch"}), I("count", 0, 40), N("wavelength", 1.5, 60), N("amplitude", 0.1, 20), W("direction"), W("edge", {"closed", "exposed"}),
                       W("kind", {"roof", "shell"}), N("overhang", 0, 12), N("thickness", 0.05, 1.5), N("lift", 0, 20), N("height", 0, 80), N("turn", -60, 60),
                       W("support", {"walls", "columns"}), N("column", 0.08, 1.2)}},
        {"roof_garden", {N("share", 0.1, 0.8), N("height", 1, 4), B("screen")}},
        // card 74C5
        {"roof_lantern", {W("at", {"centre", "center", "middle", "ridge", "scattered"}), W("form", {"box", "raised"}), I("count", 1, 8), N("size", 0.01, 0.6), N("width", 0.6, 40),
                          N("depth", 0.6, 40), N("rise", 0.15, 8), N("vary", 0, 0.6), W("glazing", {"all", "one_side", "two_sides", "vent", "open"}), W("toward"),
                          W("face", {"glass", "louvre", "pv"}), W("top", {"flat", "shed"}), N("slope", 0, 35), N("length", 0.05, 1), I("well", 0, 3), L("place", -1, 1), SEED()}},
        {"clerestory", {W("at", {"eave", "step", "crown"}), N("height", 0.2, 5), N("share", 0.1, 1), N("mullions", 0.5, 6), N("inset", 0.3, 20), N("overhang", 0, 3),
                        N("width", 0.6, 8), W("face", {"glass", "louvre"}), W("glazing", {"all", "vent"}), ON()}},
        {"dome", {N("size", 0.2, 0.9), N("drum", 0, 8), B("lantern")}},
        {"pediment", {W("shape", {"triangle", "segmental"}), N("width", 0.2, 1), N("pitch", 8, 35), N("depth", 0.3, 4), ON()}},
        {"tall_parapet", {N("height", 1, 5), N("thickness", 0.15, 0.8), I("openings", 0, 6), ON()}},
        {"ramp", {I("to", 1, 3), N("width", 1.2, 5), N("slope", 0.04, 0.12), ON()}},
        // card 74C4: site elements (StyleMovesSite.cpp)
        {"reflecting_pool", {W("where"), W("edge", {"wall", "flush"}), N("depth", 0.1, 0.5), L("size", 2, 200), N("length", 2, 200), N("width", 2, 200), N("gap", 0, 40), N("offset", -1, 1), N("plot", 5, 150),
                             B("forecourt"), B("causeway")}},  // card 74K
        {"procession_path", {W("where"), W("aim", {"mass", "ring", "pool"}), N("length", 6, 150), N("width", 1.2, 8), N("low_walls", 0, 2.5), N("descend", 0, 4), N("gap", 0, 40), N("offset", -1, 1), N("plot", 5, 150)}},
        {"name_wall", {W("where"), N("length", 3, 100), N("height", 0.6, 4), N("thickness", 0.2, 1.5), N("gap", 0, 60), N("offset", -1, 1), N("plot", 5, 150)}},
        {"post_field", {W("where"), I("rows", 0, 40), I("cols", 0, 40), N("spacing", 0.5, 8), N("height", 1, 12), N("diameter", 0.03, 0.5), N("jitter", 0, 0.5), SEED(), B("under_roof"), N("gap", 0, 60), N("offset", -1, 1), N("plot", 5, 150)}},
        {"sunken_ring", {W("where"), W("toward"), N("diameter", 8, 80), N("sink", 0.3, 3), N("bench", 0, 1.5), N("wall", 0.3, 1.5), N("opening", 1.2, 10), N("gap", 0, 60), N("offset", -1, 1), N("plot", 5, 150)}},
        {"arc_enclosure", {W("where"), N("radius", 6, 60), N("sweep", 90, 300), N("depth", 1.5, 8), N("height", 2.2, 6), N("spacing", 1.5, 8), N("pier", 0.3, 1.5), N("gap", 0, 40), N("plot", 5, 150)}},
        // card 74C8: below the ground (BelowGrade.cpp, BelowGradeCover.cpp)
        {"ground_plane", {N("margin", 0, 40), N("thickness", 0.1, 1), N("plot", 5, 150)}},
        {"below_grade", {I("storeys", 0, 4), N("level_height", 3, 12), N("depth", 2, 40), W("hall", {"auto", "none"}), L("hall_size", 4, 300), O("stair_hole"), O("sunken_court"),
                         I("lightwells", 0, 12), N("lightwell_size", 1, 6), N("sink", 0, 15), N("moat", 0, 10), N("plot", 5, 150), N("margin", 0, 40)}},
        {"entrance_cover", {W("kind", {"canopy", "disc", "shell", "vault", "wavy_wall", "terraces", "umbrella"}), N("overhang", 0, 8), N("height", 2.4, 15), N("thickness", 0.05, 1.5),
                            W("support", {"posts", "umbrella"}), N("column", 0.08, 1.5), N("spacing", 2, 15), W("enclosure", {"open", "glass"}), B("pointed"), B("cross"),
                            I("waves", 0, 12), N("amplitude", 0.2, 4), I("tiers", 1, 6), N("rise", 0.3, 3), N("tread", 1, 8), B("planted"), I("hole", 0, 4)}},
        // card 74C9: a footbridge as the building (Bridge.cpp)
        {"bridge", {W("shape", {"straight", "arch", "s_curve", "ring_chain"}), {"path", "points", 0, 0, {}}, N("length", 3, 150), N("width", 1.2, 30), N("thickness", 0.1, 2), N("rise", 0, 20),
                    W("over", {"river", "road", "valley", "ground"}), N("height", 0, 30), N("depth", 0, 60), B("water"), N("parapet", 0.6, 6), N("wall", 0.05, 1.5), N("below", 0, 4),
                    W("web", {"solid", "truss", "slats"}), W("top", {"flat", "arch"}), N("swell", 0, 10), W("support", {"abutments", "piers", "raked_piers", "cable", "none"}), I("count", 0, 12),
                    N("spacing", 5, 60), N("tilt", 0, 45), W("landing", {"level", "stair", "ramp"}), W("material", {"style", "white", "timber", "weathering", "concrete", "green"}),
                    N("radius", 3, 80), N("amplitude", 0, 60), O("fins"), B("light")}},
    };
    return T;
}

// stick_lattice's shutters (card 73A).
const std::vector<Param>& shutterParams()
{
    static const std::vector<Param> P = {N("width", 0.4, 4), N("open_share", 0, 1), L("angle", 0, 180), W("states"), W("hinge", {"left", "right", "random"}), SEED()};
    return P;
}

// Card 74C2: the facade region's own keys.
const std::vector<Param>& regionParams()
{
    static const std::vector<Param> P = {L("x", 0, 1), L("y", 0, 1), ON(), BAYS(), WIDTHS(), MARK()};
    return P;
}

// Card 74C8: below_grade's stair_hole and sunken_court.
const std::vector<Param>& stairHoleParams()
{
    static const std::vector<Param> P = {W("where"), W("toward"), N("width", 2.4, 20), N("length", 3, 60), I("steps", 6, 200), B("escalator"), I("escalators", 1, 3),
                                         I("count", 1, 4), N("spacing", 3, 60), N("gap", 0, 60), N("offset", -1, 1)};
    return P;
}
const std::vector<Param>& sunkenCourtParams()
{
    static const std::vector<Param> P = {W("where"), N("length", 3, 80), N("width", 3, 80), N("size", 3, 80), N("depth", 1, 15), W("access", {"stairs", "ramp"}), N("gap", 0, 60), N("offset", -1, 1)};
    return P;
}

// Card 74C9: the bridge's fins.
const std::vector<Param>& finParams()
{
    static const std::vector<Param> P = {N("spacing", 0.2, 5), N("height", 0.3, 8), B("over"), N("gap", 0, 6), N("depth", 0.05, 1), N("thickness", 0.02, 0.3), W("colours"), W("gradient")};
    return P;
}

// The keys of an object parameter (shutters, region; card 74C8: stair_hole, sunken_court; card 74C9: the bridge's fins).
const std::vector<Param>& subParams(const std::string& key)
{
    if (key == "region") return regionParams();
    if (key == "stair_hole") return stairHoleParams();
    if (key == "sunken_court") return sunkenCourtParams();
    if (key == "fins") return finParams();
    return shutterParams();
}

// Keys every step may carry besides its op's parameters.
const std::vector<std::string>& stepKeys()
{
    static const std::vector<std::string> K = {"op", "name", "note", "after", "optional", "state", "fit"};
    return K;
}

// The ops a `state` block (73A's state distribution) feeds: the key its states set, the range of a state's value, the
// units it is drawn by, and where it goes in the executor's move.
struct StateUse {
    std::string valueKey;
    double lo = 0, hi = 1;
    std::vector<std::string> units;
    bool sync = true;  // the op reads a sync chance (pair_sync)
};
const std::map<std::string, StateUse>& stateUses()
{
    static const std::map<std::string, StateUse> U = {
        {"awnings", {"drop", 0, 1, {"panel", "home"}, true}},
        {"stick_lattice", {"angle", 0, 180, {"leaf"}, false}},
    };
    return U;
}

// ---- the library

struct Library {
    Json schema;
    std::string schemaError;
    std::vector<std::string> ids;
    std::map<std::string, Json> entries;
    std::map<std::string, std::string> texts;
    std::set<std::string> broken;
    std::vector<std::string> problems;
};

// The files read (not yet checked: checking an entry asks the library for the other ids).
Library& loaded()
{
    static Library L;
    static std::once_flag once;
    std::call_once(once, [] {
        for (const EntryText& t : kTexts)
            if (std::string(t.name) == "schema") {
                std::string why;
                if (auto v = json::parse(t.text, &why)) L.schema = *v;
                else L.schemaError = "schema.json: " + why;
            }
        if (!L.schemaError.empty()) L.problems.push_back(L.schemaError);

        for (const EntryText& t : kTexts) {
            const std::string name = t.name;
            if (name == "schema") continue;
            std::string why;
            auto v = json::parse(t.text, &why);
            if (!v || !v->isObject()) {
                L.problems.push_back(name + ".json: " + (v ? std::string("an entry is a JSON object {\"id\": ...}") : why));
                L.broken.insert(name);
                L.entries[name] = Json::object();
                L.texts[name] = t.text;
                continue;
            }
            L.entries[name] = *v;
            L.texts[name] = t.text;
        }
        for (const auto& [id, e] : L.entries) L.ids.push_back(id);
    });
    return L;
}

// The library, every entry checked.
const Library& lib()
{
    static std::once_flag once;
    Library& L = loaded();
    std::call_once(once, [&L] {
        for (const std::string& name : L.ids) {
            if (L.broken.count(name)) continue;
            const Json& e = L.entries[name];
            std::vector<std::string> errs;
            if (e.str("id") != name) errs.push_back("its id is \"" + e.str("id") + "\" (the file is named after the id)");
            for (const std::string& x : validate(e)) errs.push_back(x);
            for (const std::string& x : errs) L.problems.push_back(name + ".json: " + x);
            if (!errs.empty()) L.broken.insert(name);
        }
    });
    return L;
}

const Json* top() { return loaded().schema.get("top"); }

std::vector<std::string> wordsIn(const char* field)
{
    const Json* t = top();
    const Json* a = t ? t->get("applies") : nullptr;
    const Json* f = a && a->get("fields") ? a->get("fields")->get(field) : nullptr;
    return stringsOf(f ? f->get("values") : nullptr);
}

// ---- checking an entry

void checkFields(const Json& v, const Json& spec, const std::string& path, const std::string& what, std::vector<std::string>& out)
{
    const std::vector<std::string> names = fieldNames(spec);
    for (const auto& [k, x] : v.fields) {
        if (!k.empty() && k[0] == '_') continue;
        if (spec.get(k)) continue;
        out.push_back((path.empty() ? k : path + "." + k) + ": no such field" + didYouMean(k, names) + "; " + what + " has " + listOf(names));
    }
    for (const std::string& n : names)
        if (spec.get(n)->flag("required") && !v.get(n)) out.push_back((path.empty() ? n : path + "." + n) + ": missing (" + spec.get(n)->str("what") + ")");
}

bool isRange(const Json& v) { return v.isArray() && v.items.size() == 2 && v.items[0].isNumber() && v.items[1].isNumber(); }
bool isChoice(const Json& v) { return v.isObject() && v.get("one_of") && v.get("one_of")->isArray() && !v.get("one_of")->items.empty(); }

// One plain value of a parameter (no range, no choice).
void checkPlain(const Param& p, const Json& v, const std::string& path, std::vector<std::string>& out)
{
    if (p.kind == "number" || p.kind == "integer") {
        if (p.key == "seed" && v.isString() && v.s == "auto") return;
        if (!v.isNumber()) {
            out.push_back(path + ": a number, a range [lo, hi] or {\"one_of\": [...]}");
            return;
        }
        if (v.n < p.lo - 1e-9 || v.n > p.hi + 1e-9) out.push_back(path + ": " + num(v.n) + " is outside what the executor takes (" + num(p.lo) + " to " + num(p.hi) + ")");
        if (p.kind == "integer" && std::fabs(v.n - std::round(v.n)) > 1e-9) out.push_back(path + ": a whole number (not " + num(v.n) + ")");
        return;
    }
    if (p.kind == "word") {
        if (!v.isString() || v.s.empty()) {
            out.push_back(path + ": a word" + (p.words.empty() ? std::string() : " (" + listOf(p.words) + ")"));
            return;
        }
        if (!p.words.empty() && std::find(p.words.begin(), p.words.end(), lower(v.s)) == p.words.end())
            out.push_back(path + ": \"" + v.s + "\" is not one of " + listOf(p.words) + didYouMean(v.s, p.words));
        return;
    }
    if (p.kind == "bool") {
        if (!v.isBool()) out.push_back(path + ": true or false");
        return;
    }
    // card 74C2: a facade region's bays and their widths
    if (p.kind == "bays") {
        if (v.isString()) {
            std::string t;
            for (char c : lower(v.s))
                if (c != ' ' && c != ',' && c != '-' && c != '|') t += c;
            if (t != "every" && t != "all" && t != "alternate" && (t.empty() || !std::all_of(t.begin(), t.end(), [](char c) { return c >= 'a' && c <= 'z'; })))
                out.push_back(path + ": every, alternate, a pattern of letters \"A B A B\" or a list of bay numbers [1, 3]");
            return;
        }
        if (v.isArray() && !v.items.empty()) {
            for (const Json& x : v.items)
                if (!x.isNumber() || std::fabs(x.n - std::round(x.n)) > 1e-9 || std::lround(x.n) == 0) {
                    out.push_back(path + ": bay numbers from 1 (negative from the far end)");
                    break;
                }
            return;
        }
        out.push_back(path + ": every, alternate, a pattern \"A B A B\" or a list of bay numbers [1, 3]");
        return;
    }
    if (p.kind == "widths") {
        std::vector<double> ws;
        if (v.isNumber()) ws.push_back(v.n);
        else if (v.isArray() && !v.items.empty())
            for (const Json& x : v.items) ws.push_back(x.isNumber() ? x.n : -1);
        else out.push_back(path + ": a bay width in metres or a list of them [6, 3]");
        for (double x : ws)
            if (x < p.lo - 1e-9 || x > p.hi + 1e-9) out.push_back(path + ": each bay " + num(p.lo) + " to " + num(p.hi) + " m");
        return;
    }
    if (p.kind == "list") {
        if (!isRange(v)) {
            out.push_back(path + ": [least, most]");
            return;
        }
        if (p.key != "panel_size" && v.items[0].n > v.items[1].n) out.push_back(path + ": [least, most] with least first");  // panel_size is [width, height]
        for (const Json& x : v.items)
            if (x.n < p.lo - 1e-9 || x.n > p.hi + 1e-9) out.push_back(path + ": " + num(x.n) + " is outside " + num(p.lo) + " to " + num(p.hi));
        return;
    }
}

// A parameter as an entry writes it: plain, a range [lo, hi] (numbers) or {"one_of": [...]}.
void checkValue(const Param& p, const Json& v, const std::string& path, std::vector<std::string>& out)
{
    if (p.kind == "object") {
        if (v.isBool() && (p.key == "stair_hole" || p.key == "sunken_court")) return;  // card 74C8: true / false, or its keys
        if (!v.isObject()) {
            out.push_back(path + ": an object {...}");
            return;
        }
        const std::vector<Param>& sub = subParams(p.key);
        std::vector<std::string> names;
        for (const Param& q : sub) names.push_back(q.key);
        for (const auto& [k, x] : v.fields) {
            if (!k.empty() && k[0] == '_') continue;
            const auto it = std::find_if(sub.begin(), sub.end(), [&](const Param& q) { return q.key == k; });
            if (it == sub.end()) {
                out.push_back(path + "." + k + ": " + p.key + " has no " + k + didYouMean(k, names) + "; it has " + listOf(names));
                continue;
            }
            checkValue(*it, x, path + "." + k, out);
        }
        return;
    }
    if (isChoice(v)) {
        for (size_t i = 0; i < v.get("one_of")->items.size(); ++i) checkPlain(p, v.get("one_of")->items[i], path + ".one_of[" + std::to_string(i) + "]", out);
        return;
    }
    if ((p.kind == "number" || p.kind == "integer") && v.isArray()) {
        if (!isRange(v)) {
            out.push_back(path + ": a range is [lo, hi], two numbers");
            return;
        }
        if (v.items[0].n > v.items[1].n) out.push_back(path + ": a range [lo, hi] with lo first (not [" + num(v.items[0].n) + ", " + num(v.items[1].n) + "])");
        checkPlain(p, v.items[0], path + "[0]", out);
        checkPlain(p, v.items[1], path + "[1]", out);
        return;
    }
    checkPlain(p, v, path, out);
}

void checkState(const std::string& op, const Json& s, const std::string& path, std::vector<std::string>& out)
{
    const auto it = stateUses().find(op);
    if (it == stateUses().end()) {
        std::vector<std::string> ops;
        for (const auto& [o, u] : stateUses()) ops.push_back(o);
        out.push_back(path + ": " + op + " takes no state block (only " + listOf(ops) + " draw a state unit by unit)");
        return;
    }
    const StateUse& u = it->second;
    if (!s.isObject()) {
        out.push_back(path + ": {\"unit\": ..., \"states\": [...], \"sync\": ..., \"seed\": ...}");
        return;
    }
    const std::vector<std::string> keys = {"unit", "states", "sync", "seed"};
    for (const auto& [k, x] : s.fields)
        if ((k.empty() || k[0] != '_') && std::find(keys.begin(), keys.end(), k) == keys.end())
            out.push_back(path + "." + k + ": no such field" + didYouMean(k, keys) + "; a state block has " + listOf(keys));
    if (const Json* un = s.get("unit"); un && (!un->isString() || std::find(u.units.begin(), u.units.end(), un->s) == u.units.end()))
        out.push_back(path + ".unit: " + op + "'s unit is " + listOf(u.units, " or "));
    const Json* states = s.get("states");
    if (!states || !states->isArray() || states->items.empty()) {
        out.push_back(path + ".states: a list of states [{\"" + u.valueKey + "\": value or [lo, hi], \"share\": 0..1}, ...]");
    } else {
        double total = 0;
        for (size_t i = 0; i < states->items.size(); ++i) {
            const Json& x = states->items[i];
            const std::string p = path + ".states[" + std::to_string(i) + "]";
            if (!x.isObject()) {
                out.push_back(p + ": {\"" + u.valueKey + "\": ..., \"share\": ...}");
                continue;
            }
            for (const auto& [k, y] : x.fields)
                if (k != u.valueKey && k != "share" && k != "name" && (k.empty() || k[0] != '_'))
                    out.push_back(p + "." + k + ": no such field" + didYouMean(k, {u.valueKey, "share", "name"}) + "; a state has " + u.valueKey + ", share, name");
            const Json* v = x.get(u.valueKey);
            Param vp{u.valueKey, "number", u.lo, u.hi, {}};
            if (!v) out.push_back(p + "." + u.valueKey + ": missing (the state's value, or a range [lo, hi])");
            else checkValue(vp, *v, p + "." + u.valueKey, out);
            const Json* sh = x.get("share");
            if (!sh || !sh->isNumber() || sh->n <= 0 || sh->n > 1) out.push_back(p + ".share: over 0 and at most 1 (the share of units in this state)");
            else total += sh->n;
            if (const Json* nm = x.get("name"); nm && (!nm->isString() || nm->s.empty() || nm->s.find_first_of(" =:,;") != std::string::npos))
                out.push_back(p + ".name: one word (\"up\", \"open\")");
        }
        if (total > 0 && std::fabs(total - 1) > 0.05) out.push_back(path + ".states: the shares add up to " + num(total) + ", not 1");
    }
    if (const Json* sy = s.get("sync")) {
        if (!u.sync) out.push_back(path + ".sync: " + op + " draws each unit alone (no sync)");
        const Json* p = sy->isObject() ? sy->get("p") : sy;
        if (!p || !p->isNumber() || p->n < 0 || p->n > 1) out.push_back(path + ".sync: a chance 0..1, or {\"within\": ..., \"p\": 0..1}");
    }
    if (const Json* sd = s.get("seed"); sd && !(sd->isNumber() || (sd->isString() && sd->s == "auto"))) out.push_back(path + ".seed: a number or \"auto\"");
}

// Card 74D: a step's fit block: {"<number key>": {"of": long|short|height, "share": x or [lo, hi], "min", "max"}}.
void checkFit(const std::vector<Param>& ps, const Json& fit, const std::string& path, std::vector<std::string>& out)
{
    if (!fit.isObject()) {
        out.push_back(path + ": {\"<key>\": {\"of\": \"long\" | \"short\" | \"height\", \"share\": [lo, hi], \"min\": m, \"max\": m}}");
        return;
    }
    std::vector<std::string> numeric;
    for (const Param& p : ps)
        if (p.kind == "number") numeric.push_back(p.key);
    for (const auto& [k, f] : fit.fields) {
        const std::string at = path + "." + k;
        if (std::find(numeric.begin(), numeric.end(), k) == numeric.end()) {
            out.push_back(at + ": only a length the op reads is sized to the mass (" + listOf(numeric) + ")" + didYouMean(k, numeric));
            continue;
        }
        if (!f.isObject()) {
            out.push_back(at + ": {\"of\": ..., \"share\": ...}");
            continue;
        }
        for (const auto& [k2, x] : f.fields)
            if (k2 != "of" && k2 != "share" && k2 != "min" && k2 != "max" && (k2.empty() || k2[0] != '_'))
                out.push_back(at + "." + k2 + ": a fit has of, share, min, max" + didYouMean(k2, {"of", "share", "min", "max"}));
        const std::string of = f.str("of");
        if (of != "long" && of != "short" && of != "height") out.push_back(at + ".of: long, short or height (the mass's side)" + didYouMean(of, {"long", "short", "height"}));
        const Json* sh = f.get("share");
        const bool okShare = sh && ((sh->isNumber() && sh->n > 0 && sh->n <= 5) ||
                                    (isRange(*sh) && sh->items[0].n > 0 && sh->items[0].n <= sh->items[1].n && sh->items[1].n <= 5));
        if (!okShare) out.push_back(at + ".share: a share of the side, a number or [lo, hi] with 0 < lo <= hi <= 5");
        for (const char* b : {"min", "max"})
            if (const Json* x = f.get(b); x && !x->isNumber()) out.push_back(at + "." + b + ": a length in metres");
        if (f.get("min") && f.get("max") && f.get("min")->isNumber() && f.get("max")->isNumber() && f.get("min")->n > f.get("max")->n)
            out.push_back(at + ": min above max");
    }
}

void checkSet(const Json& set, const std::string& path, std::vector<std::string>& out)
{
    if (!set.isObject() || set.fields.empty()) {
        out.push_back(path + ": {\"layer.field\": value, ...} (\"roof.cover\": \"W=2.4 S=1.0\")");
        return;
    }
    const Json& S = st::schema();
    const Json* layers = S.get("layers");
    std::vector<std::string> layerNames = layers ? fieldNames(*layers) : std::vector<std::string>{};
    layerNames.push_back("roles");
    for (const auto& [k, v] : set.fields) {
        const size_t dot = k.find('.');
        const std::string layer = k.substr(0, dot), field = dot == std::string::npos ? std::string() : k.substr(dot + 1);
        if (dot == std::string::npos || field.empty()) {
            out.push_back(path + "." + k + ": a style field is written layer.field (\"roof.cover\")");
            continue;
        }
        if (layer == "roles") {
            // card 74C1: existing and new, and the relation, its joint and the old part's finish
            if (field == "relation" || field == "finish") {
                if (!v.isString()) out.push_back(path + "." + k + ": a word (" + std::string(field == "relation" ? "stack, front_back, wrap, face, roof, inside" : "brick, render, stone, concrete") + ")");
                continue;
            }
            if (field != "heavy" && field != "light" && field != "existing" && field != "new" && field != "joint")
                out.push_back(path + "." + k + ": roles are heavy, light, existing, new, relation, joint and finish");
            if (!v.isObject()) out.push_back(path + "." + k + ": " + (field == "joint" ? "{type, size, depth, side, colour}" : "a part style {layer: {field: value}}"));
            continue;
        }
        const Json* L = layers ? layers->get(layer) : nullptr;
        if (!L || layer == "about" || layer == "moves" || layer == "recognition") {
            out.push_back(path + "." + k + ": \"" + layer + "\" is no layer a move may set" + didYouMean(layer, layerNames));
            continue;
        }
        const Json* F = L->get(field);
        if (!F || field[0] == '_') {
            out.push_back(path + "." + k + ": " + layer + " has no " + field + didYouMean(field, fieldNames(*L)));
            continue;
        }
        if (isRange(v) && F->str("type") != "number" && F->str("type") != "integer")
            out.push_back(path + "." + k + ": a range only for a number (" + layer + "." + field + " is " + F->str("type") + ")");
    }
}

}  // namespace

// ---- validation

std::vector<std::string> validate(const Json& e, const std::set<std::string>& own)
{
    std::vector<std::string> out;
    if (!e.isObject()) return {"an entry is a JSON object {\"id\": ..., \"steps\": [...], ...}"};
    const Json* t = top();
    if (!t) return {"the format (schema.json) is missing"};
    checkFields(e, *t, "", "an entry", out);
    for (const char* k : {"id", "name", "name_zh", "what", "what_zh", "status", "workaround", "workaround_zh"})
        if (const Json* v = e.get(k); v && (!v->isString() || v->s.empty())) out.push_back(std::string(k) + ": a text (\"...\")");
    const std::string id = e.str("id");
    bool idOk = !id.empty() && id.size() <= 64 && id.front() != '-' && id.back() != '-';
    for (char c : id) idOk = idOk && (std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-');
    if (e.get("id") && !idOk) out.push_back("id: \"" + id + "\" must be lower case letters, digits and - (\"resident-awnings\")");
    if (const Json* n = e.get("name_zh"); n && n->isString() && !hasChinese(n->s)) out.push_back("name_zh: the Chinese name");

    // found_by: the client's words, both languages
    if (const Json* fb = e.get("found_by")) {
        if (!fb->isObject()) {
            out.push_back("found_by: {\"effect\": [...], \"situation\": [...], \"problem\": [...]}");
        } else {
            const Json* spec = t->get("found_by") ? t->get("found_by")->get("fields") : nullptr;
            if (spec) checkFields(*fb, *spec, "found_by", "found_by", out);
            bool zh = false, en = false;
            for (const char* k : {"effect", "situation", "problem"}) {
                const Json* l = fb->get(k);
                if (!l) continue;
                if (!l->isArray() || l->items.empty()) {
                    out.push_back(std::string("found_by.") + k + ": a list of phrases [\"...\", ...]");
                    continue;
                }
                bool lzh = false, len = false;
                for (const Json& p : l->items) {
                    if (!p.isString() || p.s.size() < 4) {
                        out.push_back(std::string("found_by.") + k + ": each a phrase (a few words)");
                        continue;
                    }
                    if (hasChinese(p.s)) lzh = true;
                    else if (hasLatin(p.s)) len = true;
                }
                zh = zh || lzh, en = en || len;
                if (std::string(k) == "effect" && !(lzh && len)) out.push_back("found_by.effect: phrases in both Chinese and English (how a client describes the look)");
            }
            if (!zh || !en) out.push_back("found_by: phrases in both Chinese and English");
        }
    }

    // applies
    if (const Json* ap = e.get("applies")) {
        if (!ap->isObject()) {
            out.push_back("applies: {\"typology\": [...], \"storeys\": [min, max], \"climate\": [...], \"site\": [...]}");
        } else {
            const Json* spec = t->get("applies") ? t->get("applies")->get("fields") : nullptr;
            if (spec) checkFields(*ap, *spec, "applies", "applies", out);
            for (const char* k : {"typology", "climate", "site"})
                if (const Json* l = ap->get(k)) {
                    const auto words = wordsIn(k);
                    if (!l->isArray() || l->items.empty()) {
                        out.push_back(std::string("applies.") + k + ": a list of words (" + listOf(words) + ")");
                        continue;
                    }
                    for (const Json& x : l->items)
                        if (!x.isString() || std::find(words.begin(), words.end(), x.s) == words.end())
                            out.push_back(std::string("applies.") + k + ": \"" + (x.isString() ? x.s : std::string("?")) + "\" is not one of " + listOf(words) +
                                          (x.isString() ? didYouMean(x.s, words) : std::string()));
                }
            if (const Json* s = ap->get("storeys")) {
                if (!isRange(*s) || s->items[0].n < 1 || s->items[1].n > 200 || s->items[0].n > s->items[1].n)
                    out.push_back("applies.storeys: [least, most] storeys, 1 to 200, least first");
            }
        }
    }

    // steps
    const std::string status = e.str("status");
    int stepCount = 0;
    if (const Json* steps = e.get("steps")) {
        if (!steps->isArray()) {
            out.push_back("steps: a list of steps [{\"op\": ..., ...}, {\"set\": {...}}]");
        } else {
            std::vector<std::string> ops;
            for (const mv::Info& i : mv::library()) ops.push_back(i.op);
            for (size_t i = 0; i < steps->items.size(); ++i) {
                const Json& s = steps->items[i];
                const std::string path = "steps[" + std::to_string(i) + "]";
                ++stepCount;
                if (!s.isObject()) {
                    out.push_back(path + ": a step {\"op\": ..., ...} or {\"set\": {...}}");
                    continue;
                }
                if (const Json* set = s.get("set")) {
                    for (const auto& [k, x] : s.fields)
                        if (k != "set" && k != "note" && (k.empty() || k[0] != '_')) out.push_back(path + "." + k + ": a set step has only set and note");
                    checkSet(*set, path + ".set", out);
                    continue;
                }
                const std::string op = s.str("op");
                const std::vector<Param>* ps = paramsOf(op);
                if (!ps) {
                    out.push_back(path + ".op: " + (op.empty() ? std::string("missing") : "\"" + op + "\" is no op of the executor") + didYouMean(op, ops) +
                                  " (describe_style name=moves lists them; an op it lacks goes in missing)");
                    continue;
                }
                std::vector<std::string> names = stepKeys();
                for (const Param& p : *ps) names.push_back(p.key);
                for (const auto& [k, v] : s.fields) {
                    if (!k.empty() && k[0] == '_') continue;
                    if (k == "op" || k == "name" || k == "note" || k == "after") {
                        if (!v.isString()) out.push_back(path + "." + k + ": a text");
                        continue;
                    }
                    if (k == "optional") {
                        if (!v.isBool()) out.push_back(path + ".optional: true or false");
                        continue;
                    }
                    if (k == "state") {
                        checkState(op, v, path + ".state", out);
                        continue;
                    }
                    if (k == "fit") {
                        checkFit(*ps, v, path + ".fit", out);
                        continue;
                    }
                    const auto it = std::find_if(ps->begin(), ps->end(), [&](const Param& p) { return p.key == k; });
                    if (it == ps->end()) {
                        out.push_back(path + "." + k + ": " + op + " reads no " + k + didYouMean(k, names) + "; it reads " + listOf(names));
                        continue;
                    }
                    checkValue(*it, v, path + "." + k, out);
                }
                if (s.get("state")) {
                    const auto su = stateUses().find(op);
                    if (su != stateUses().end() && op == "awnings" && s.get("drop")) out.push_back(path + ": drop and a state block both say how far the awnings drop; keep one");
                    if (su != stateUses().end() && op == "stick_lattice" && s.get("shutters") && s.get("shutters")->get("states"))
                        out.push_back(path + ": shutters.states and a state block both give the leaves' states; keep one");
                }
            }
        }
    }

    // status and what is missing
    const std::vector<std::string> statuses = {"ready", "partial", "needs_op"};
    if (e.get("status") && std::find(statuses.begin(), statuses.end(), status) == statuses.end())
        out.push_back("status: \"" + status + "\" is not one of " + listOf(statuses) + didYouMean(status, statuses));
    const Json* missing = e.get("missing");
    const bool hasMissing = missing && missing->isArray() && !missing->items.empty();
    if (missing && !missing->isArray()) out.push_back("missing: a list [{\"op\": ..., \"what\": ..., \"cases\": n}, ...]");
    if (status == "ready" && hasMissing)
        out.push_back("status: ready, yet missing lists what it lacks (partial or needs_op; a variant it cannot make while the signature runs goes in variants_missing)");
    if (status == "ready" && stepCount == 0) out.push_back("status: ready with no steps");
    if (status == "partial" && stepCount == 0) out.push_back("status: partial with no steps (needs_op when nothing runs)");
    if ((status == "partial" || status == "needs_op") && !hasMissing) out.push_back("missing: a " + status + " entry says what it lacks");
    // card 74I: variants the executor lacks while the signature runs (a ready entry stays ready)
    const Json* variants = e.get("variants_missing");
    if (variants && (!variants->isArray() || variants->items.empty())) out.push_back("variants_missing: a list [{\"op\": ..., \"what\": ..., \"cases\": n}, ...] (leave it out when none)");
    if (status == "needs_op" && variants && variants->isArray() && !variants->items.empty())
        out.push_back("variants_missing: a needs_op entry has no signature that runs (its ops go in missing)");
    const std::pair<const Json*, std::string> lists[] = {{hasMissing ? missing : nullptr, "missing"},
                                                         {variants && variants->isArray() ? variants : nullptr, "variants_missing"}};
    for (const auto& [list, name] : lists)
        for (size_t i = 0; list && i < list->items.size(); ++i) {
            const Json& m = list->items[i];
            const std::string path = name + "[" + std::to_string(i) + "]";
            if (!m.isObject()) {
                out.push_back(path + ": {\"op\": ..., \"what\": ..., \"cases\": n}");
                continue;
            }
            checkFields(m, *(t->get("missing") && t->get("missing")->get("items") ? t->get("missing")->get("items") : t), path, "a missing op", out);
            const std::string op = m.str("op");
            if (op.find('.') == std::string::npos && mv::info(op)) out.push_back(path + ".op: \"" + op + "\" is in the executor already");
            if (const Json* c = m.get("cases"); c && (!c->isNumber() || c->n < 1 || std::fabs(c->n - std::round(c->n)) > 1e-9))
                out.push_back(path + ".cases: how many cases need it (1 or more)");
        }

    // pairs and conflicts
    std::set<std::string> known(own);
    for (const auto& [k, x] : loaded().entries) known.insert(k);
    std::set<std::string> pairs;
    for (const char* k : {"pairs_with", "conflicts_with"})
        if (const Json* l = e.get(k)) {
            if (!l->isArray()) {
                out.push_back(std::string(k) + ": a list of entry ids");
                continue;
            }
            for (const Json& x : l->items) {
                if (!x.isString()) {
                    out.push_back(std::string(k) + ": entry ids (\"...\")");
                    continue;
                }
                if (x.s == id) out.push_back(std::string(k) + ": \"" + x.s + "\" is this entry");
                else if (!known.count(x.s)) out.push_back(std::string(k) + ": \"" + x.s + "\" is no entry" + didYouMean(x.s, std::vector<std::string>(known.begin(), known.end())));
                if (std::string(k) == "pairs_with") pairs.insert(x.s);
                else if (pairs.count(x.s)) out.push_back("conflicts_with: \"" + x.s + "\" is in pairs_with too");
            }
        }

    // checks
    std::vector<std::string> ms;
    for (const auto& [m, w] : measures()) ms.push_back(m);
    if (const Json* ck = e.get("check")) {
        if (!ck->isArray()) {
            out.push_back("check: a list [{\"measure\": ..., \"min\": ...}, ...]");
        } else {
            for (size_t i = 0; i < ck->items.size(); ++i) {
                const Json& c = ck->items[i];
                const std::string path = "check[" + std::to_string(i) + "]";
                if (!c.isObject()) {
                    out.push_back(path + ": {\"measure\": ..., \"min\": ..., \"max\": ...}");
                    continue;
                }
                if (const Json* spec = t->get("check") ? t->get("check")->get("items") : nullptr) checkFields(c, *spec, path, "a check", out);
                const std::string m = c.str("measure");
                if (std::find(ms.begin(), ms.end(), m) == ms.end()) out.push_back(path + ".measure: \"" + m + "\" is no measure" + didYouMean(m, ms) + "; the measures: " + listOf(ms));
                for (const char* k : {"min", "max"})
                    if (const Json* x = c.get(k); x && !x->isNumber()) out.push_back(path + "." + k + ": a number");
                if (!c.get("min") && !c.get("max")) out.push_back(path + ": a min, a max or both");
                if (const Json* f = c.get("fit")) {  // card 74D
                    const std::string of = f->isObject() ? f->str("of") : std::string();
                    const Json* sh = f->isObject() ? f->get("share") : nullptr;
                    if (of != "long" && of != "short" && of != "height") out.push_back(path + ".fit.of: long, short or height (the mass's side)");
                    if (!sh || !sh->isNumber() || sh->n <= 0 || sh->n > 5) out.push_back(path + ".fit.share: the min as a share of that side (0 < share <= 5)");
                    if (!c.get("min")) out.push_back(path + ".fit: the check keeps a written min for when the mass is unknown");
                }
                if ((m == "kind_count" || m == "reach_out" || m == "region_share" || m == "bay_alternation") && c.str("kind").empty())
                    out.push_back(path + ".kind: " + m + " counts the pieces of one kind (\"awning\", \"lattice\")");
            }
        }
    }
    if (status == "ready" && (!e.get("check") || !e.get("check")->isArray() || e.get("check")->items.empty()))
        out.push_back("check: a ready entry says how to see it was done (one check or more)");

    // cases
    if (const Json* cs = e.get("cases")) {
        if (!cs->isArray() || cs->items.empty()) {
            out.push_back("cases: at least one case [{\"name\": ..., \"learned\": ...}]");
        } else {
            for (size_t i = 0; i < cs->items.size(); ++i) {
                const Json& c = cs->items[i];
                const std::string path = "cases[" + std::to_string(i) + "]";
                if (!c.isObject()) {
                    out.push_back(path + ": {\"name\": ..., \"architects\": ..., \"year\": ..., \"url\": ..., \"learned\": ...}");
                    continue;
                }
                if (const Json* spec = t->get("cases") ? t->get("cases")->get("items") : nullptr) checkFields(c, *spec, path, "a case", out);
                if (const Json* u = c.get("url"); u && (!u->isString() || u->s.rfind("https://", 0) != 0)) out.push_back(path + ".url: a web address (https://...)");
                if (const Json* y = c.get("year"); y && !y->isNumber() && !y->isString()) out.push_back(path + ".year: a year or a span (\"1950-1974\")");
                if (const Json* a = c.get("architects"); a && !a->isString() && !a->isArray()) out.push_back(path + ".architects: a name or a list of names");
                if (c.str("learned").size() < 6) out.push_back(path + ".learned: what was learned, in our own words");
            }
        }
    }
    if (!out.empty()) return out;

    // last, the whole: drawn with a seed and laid over the neutral style, it is a valid style
    Resolved r = resolve(e, 1);
    if (!r.ok) return {"steps: " + r.why};
    Json neutral, withIt;
    std::string why;
    if (st::resolve("neutral", neutral, why) && !applyTo(neutral, r, withIt, why)) out.push_back("steps: laid over a style: " + why);
    return out;
}

// ---- the library's calls

std::vector<std::string> ids() { return lib().ids; }

const Json* entry(const std::string& id)
{
    const auto& E = lib().entries;
    const auto it = E.find(id);
    return it == E.end() ? nullptr : &it->second;
}

std::string entryText(const std::string& id)
{
    const auto& T = lib().texts;
    const auto it = T.find(id);
    return it == T.end() ? std::string() : it->second;
}

const Json& schema() { return lib().schema; }

std::vector<std::string> problems() { return lib().problems; }

bool usable(const std::string& id) { return entry(id) && !lib().broken.count(id); }

std::vector<std::string> withStatus(const std::string& status)
{
    std::vector<std::string> out;
    for (const std::string& id : lib().ids)
        if (usable(id) && entry(id)->str("status") == status) out.push_back(id);
    return out;
}

bool conflict(const std::string& a, const std::string& b)
{
    auto names = [](const std::string& x, const std::string& y) {
        const Json* e = entry(x);
        const Json* l = e ? e->get("conflicts_with") : nullptr;
        if (l && l->isArray())
            for (const Json& v : l->items)
                if (v.isString() && v.s == y) return true;
        return false;
    };
    return names(a, b) || names(b, a);
}

const std::vector<Param>* paramsOf(const std::string& op)
{
    const auto& T = paramTable();
    const auto it = T.find(op);
    return it == T.end() ? nullptr : &it->second;
}

std::vector<std::pair<std::string, std::string>> measures()
{
    fit::registerMeasures();
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& n : fit::measureNames()) {
        const dn::form::MeasureKind* k = dn::form::measureKind(n);
        out.push_back({n, k ? k->what : std::string()});
    }
    // the library's own, cheap, on the building's pieces (checks() below)
    out.push_back({"kind_count", "pieces of one kind (the check's kind: awning, lattice, ledge, louvre ...; a prefix) the moves made"});
    out.push_back({"reach_out", "how far pieces of one kind (the check's kind) reach past the mass in plan (metres)"});
    out.push_back({"rise_over_roof", "how far pieces (of the check's kind, else any but the walls' own) rise over the mass's top (metres)"});
    out.push_back({"awning_variety", "how much the awnings' drops differ panel to panel (their spread over the mean; a panel rolled up counts 0)"});
    out.push_back({"floor_spread", "how much the storeys' floor areas differ: 1 less the smallest over the largest (corners cut, terraces, a court)"});
    out.push_back({"existing_share", "card 74C1: the share of the facades (walls and glass) built in the existing manner, of the old and new parts' (0..1)"});
    out.push_back({"joint_gap", "card 74C1: the old / new joint's size in metres (a shadow gap's height, a link's width, a skin's clearance; 0: no joint)"});
    // card 74C2: a treatment on part of a facade
    out.push_back({"region_share", "the share of a facade pieces of one kind (the check's kind: lattice, rib, panel, brick ...) cover, on the side they cover most (0..1)"});
    out.push_back({"bay_alternation", "the separate stretches pieces of one kind (the check's kind) make along the facade they cover most (alternate bays: 2 or more)"});
    return out;
}

std::string formatText()
{
    std::ostringstream o;
    const Json* t = top();
    o << "A design move (data/design_moves/<id>.json, card 74A): a reusable design action, found by the client's words and run with the executor's ops.\n";
    if (const Json* n = lib().schema.get("_note"); n && n->isString()) o << n->s << "\n";
    if (t)
        for (const auto& [k, v] : t->fields) {
            if (!k.empty() && k[0] == '_') continue;
            o << "- " << k << (v.flag("required") ? " (required)" : "") << ": " << v.str("what") << "\n";
            if (const Json* f = v.get("fields"))
                for (const auto& [k2, v2] : f->fields) {
                    if (!k2.empty() && k2[0] == '_') continue;
                    o << "    " << k2 << ": " << v2.str("what");
                    if (const auto vals = stringsOf(v2.get("values")); !vals.empty()) o << " (" << listOf(vals) << ")";
                    o << "\n";
                }
            if (const Json* f = v.get("items"))
                for (const auto& [k2, v2] : f->fields)
                    if (k2.empty() || k2[0] != '_') o << "    " << k2 << ": " << v2.str("what") << "\n";
        }
    o << "Ops that take a state block: ";
    bool first = true;
    for (const auto& [op, u] : stateUses()) o << (first ? "" : ", ") << op << " (states set " << u.valueKey << ", unit " << listOf(u.units, "|") << ")", first = false;
    o << ".\nMeasures a check may name:\n";
    for (const auto& [m, w] : measures()) o << "- " << m << ": " << w << "\n";
    return o.str();
}

// ---- finding

namespace {

// English words (3 letters or more, a few common ones left out) and Chinese characters in pairs.
std::vector<std::string> tokensOf(const std::string& s)
{
    static const std::set<std::string> stop = {"the", "and", "for", "with", "that", "this", "from", "into", "are", "its", "not", "one", "out", "over", "want", "need", "like"};
    std::vector<std::string> out;
    std::string word;
    std::vector<std::string> cjk;
    auto flushWord = [&] {
        if (word.size() >= 3 && !stop.count(word)) out.push_back(word.size() > 4 && word.back() == 's' ? word.substr(0, word.size() - 1) : word);
        word.clear();
    };
    auto flushCjk = [&] {
        for (size_t i = 0; i + 1 < cjk.size(); ++i) out.push_back(cjk[i] + cjk[i + 1]);
        if (cjk.size() == 1) out.push_back(cjk[0]);
        cjk.clear();
    };
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            flushCjk();
            if (std::isalnum(c)) word += char(std::tolower(c));
            else flushWord();
            ++i;
            continue;
        }
        flushWord();
        size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
        len = std::min(len, s.size() - i);
        const std::string ch = s.substr(i, len);
        // CJK ideographs only (punctuation like ， 、 （ ends a run)
        if (len == 3 && c >= 0xE4 && c <= 0xE9) cjk.push_back(ch);
        else flushCjk();
        i += len;
    }
    flushWord();
    flushCjk();
    return out;
}

}  // namespace

std::vector<std::string> wordsOf(const std::string& text) { return tokensOf(text); }

const std::vector<Phrase>& phraseIndex()
{
    static std::vector<Phrase> P;
    static std::once_flag once;
    std::call_once(once, [] {
        for (const std::string& id : lib().ids) {
            if (!usable(id)) continue;
            const Json& e = *entry(id);
            for (const char* k : {"name", "name_zh"})
                if (const std::string s = e.str(k); !s.empty()) P.push_back({id, "name", s, hasChinese(s)});
            if (const Json* fb = e.get("found_by"))
                for (const char* k : {"effect", "situation", "problem"})
                    for (const std::string& s : stringsOf(fb->get(k))) P.push_back({id, k, s, hasChinese(s)});
        }
    });
    return P;
}

std::vector<Hit> match(const std::string& words, int limit)
{
    const std::vector<std::string> q = tokensOf(words);
    std::set<std::string> qs(q.begin(), q.end());
    std::map<std::string, Hit> by;
    if (qs.empty()) return {};
    for (const Phrase& p : phraseIndex()) {
        const std::vector<std::string> pt = tokensOf(p.text);
        if (pt.empty()) continue;
        std::set<std::string> ps(pt.begin(), pt.end());
        int common = 0;
        for (const std::string& x : ps) common += qs.count(x) ? 1 : 0;
        if (!common) continue;
        const double weight = p.field == "name" ? 1.2 : p.field == "effect" ? 1.0 : p.field == "problem" ? 0.9 : 0.8;
        // the share of the phrase the words cover and of the words the phrase covers
        const double s = weight * (double(common) / std::sqrt(double(ps.size()) * double(qs.size())));
        Hit& h = by[p.id];
        h.id = p.id;
        h.score += s;
        h.matched.push_back(p.field + ": " + p.text);
    }
    std::vector<Hit> out;
    for (auto& [id, h] : by) out.push_back(std::move(h));
    std::sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) { return a.score != b.score ? a.score > b.score : a.id < b.id; });
    if (limit > 0 && int(out.size()) > limit) out.resize(size_t(limit));
    return out;
}

// ---- running

namespace {

std::uint64_t fnv(const std::string& s)
{
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) h ^= c, h *= 1099511628211ULL;
    return h;
}

// A stream of its own for each step's key: the same seed draws the same value whatever the other steps do.
std::mt19937 streamFor(const std::string& id, int seed, int step, const std::string& key)
{
    const std::uint64_t h = fnv(id + "#" + std::to_string(step) + "." + key) ^ (std::uint64_t(unsigned(seed)) * 0x9E3779B97F4A7C15ULL);
    return std::mt19937(unsigned(h ^ (h >> 32)));
}

double round2(double v) { return std::round(v * 100) / 100; }

std::string text(const Json& v)
{
    if (v.isString()) return v.s;
    if (v.isNumber()) return num(v.n);
    if (v.isBool()) return v.b ? "true" : "false";
    return json::write(v);
}

// Draws a value written as a range or a choice; plain values stay. `integer`: whole numbers.
Json draw(const Json& v, std::mt19937& g, bool integer, std::string& from)
{
    if (isChoice(v)) {
        const auto& items = v.get("one_of")->items;
        from = json::write(*v.get("one_of"));
        return items[size_t(dn::UniformInt(0, int(items.size()) - 1)(g))];
    }
    if (isRange(v)) {
        const double lo = v.items[0].n, hi = v.items[1].n;
        from = "[" + num(lo) + ", " + num(hi) + "]";
        if (integer) return Json::number(double(dn::UniformInt(int(std::ceil(lo - 1e-9)), int(std::floor(hi + 1e-9)))(g)));
        return Json::number(round2(lo + (hi - lo) * dn::UniformReal(0, 1)(g)));
    }
    return v;
}

int autoSeed(const std::string& id, int seed, int step, const std::string& key)
{
    auto g = streamFor(id, seed, step, key + "#seed");
    return dn::UniformInt(1, 999999)(g);
}

// The state block in the executor's words: "name=lo-hi:share ...".
std::string tiersText(const Json& states, const std::string& valueKey)
{
    std::string out;
    for (size_t i = 0; i < states.items.size(); ++i) {
        const Json& x = states.items[i];
        const Json* v = x.get(valueKey);
        std::string val = !v ? "0" : isRange(*v) ? num(v->items[0].n) + "-" + num(v->items[1].n) : num(v->n);
        out += (out.empty() ? "" : " ") + x.str("name", "s" + std::to_string(i + 1)) + "=" + val + ":" + num(x.num("share", 0));
    }
    return out;
}

void deepMerge(Json& into, const Json& over)
{
    for (const auto& [k, v] : over.fields) {
        Json* have = nullptr;
        for (auto& [k2, v2] : into.fields)
            if (k2 == k) have = &v2;
        if (have && have->isObject() && v.isObject()) deepMerge(*have, v);
        else into.set(k, v);
    }
}

}  // namespace

double MassSize::of(const std::string& which) const
{
    return which == "long" ? longSide : which == "short" ? shortSide : which == "height" ? height : 0;
}

MassSize massSizeOf(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre)
{
    ON_BoundingBox bb;
    for (const auto& g : masses)
        if (g) bb.Union(g->BoundingBox());
    MassSize m;
    if (!bb.IsValid() || metre <= 0) return m;
    const double a = (bb.m_max.x - bb.m_min.x) / metre, b = (bb.m_max.y - bb.m_min.y) / metre;
    m.longSide = std::max(a, b), m.shortSide = std::min(a, b), m.height = (bb.m_max.z - bb.m_min.z) / metre;
    return m;
}

Resolved resolve(const Json& e, int seed, const Json& overrides) { return resolve(e, seed, overrides, MassSize{}); }

Resolved resolve(const Json& e, int seed, const Json& overrides, const MassSize& size)
{
    Resolved r;
    r.id = e.str("id");
    r.seed = seed;
    if (const Json* m = e.get("missing"); m && m->isArray())
        for (const Json& x : m->items) r.missing.push_back(x.str("op") + (x.str("what").empty() ? std::string() : ": " + x.str("what")));
    if (const Json* m = e.get("variants_missing"); m && m->isArray())
        for (const Json& x : m->items) r.variantsMissing.push_back(x.str("op") + (x.str("what").empty() ? std::string() : ": " + x.str("what")));
    const Json* steps = e.get("steps");
    if (!steps || !steps->isArray()) {
        r.ok = true;  // a needs_op entry may have no steps
        return r;
    }
    for (size_t i = 0; i < steps->items.size(); ++i) {
        Json s = steps->items[i];
        const int si = int(i);
        // overrides: "<step>.<key>" or "<key>" (every step that has it, or that op's own key)
        std::set<std::string> given;
        if (overrides.isObject())
            for (const auto& [k, v] : overrides.fields) {
                const size_t dot = k.find('.');
                if (dot != std::string::npos && std::isdigit(static_cast<unsigned char>(k[0]))) {
                    if (std::atoi(k.substr(0, dot).c_str()) == si) s.set(k.substr(dot + 1), v), given.insert(k.substr(dot + 1));
                } else if (s.get(k) || (s.get("op") && paramsOf(s.str("op")) &&
                                        std::any_of(paramsOf(s.str("op"))->begin(), paramsOf(s.str("op"))->end(), [&](const Param& p) { return p.key == k; }) &&
                                        steps->items.size() == 1)) {
                    s.set(k, v), given.insert(k);
                }
            }
        // card 74D: values sized to the mass (a value given in params wins)
        std::map<std::string, std::string> fitNote;
        if (const Json* fit = s.get("fit"); fit && fit->isObject() && size.known()) {
            const std::vector<Param>* fps = paramsOf(s.str("op"));
            for (const auto& [k, f] : fit->fields) {
                if (given.count(k) || !f.isObject()) continue;
                const double dim = size.of(f.str("of"));
                const Json* sh = f.get("share");
                if (dim <= 0 || !sh) continue;
                double lo = isRange(*sh) ? sh->items[0].n : sh->n, hi = isRange(*sh) ? sh->items[1].n : sh->n;
                lo *= dim, hi *= dim;
                double cl = -1e300, ch = 1e300;
                if (fps)
                    for (const Param& p : *fps)
                        if (p.key == k && p.hi > p.lo) cl = p.lo, ch = p.hi;
                if (const Json* mn = f.get("min")) cl = std::max(cl, mn->n);
                if (const Json* mx = f.get("max")) ch = std::min(ch, mx->n);
                lo = std::clamp(lo, cl, std::max(cl, ch)), hi = std::clamp(hi, cl, std::max(cl, ch));
                Json range = Json::array();
                range.push(Json::number(round2(lo)));
                range.push(Json::number(round2(hi)));
                s.set(k, range);
                fitNote[k] = "fit: " + (isRange(*sh) ? num(sh->items[0].n) + "-" + num(sh->items[1].n) : num(sh->n)) + " x " + f.str("of") + " " + num(round2(dim)) + " m";
            }
        }
        if (const Json* set = s.get("set")) {
            for (const auto& [path, v] : set->fields) {
                const size_t dot = path.find('.');
                if (dot == std::string::npos) {
                    r.why = "steps[" + std::to_string(i) + "].set." + path + ": layer.field";
                    return r;
                }
                auto g = streamFor(r.id, seed, si, path);
                std::string from;
                Json val = draw(v, g, false, from);
                const std::string layer = path.substr(0, dot), field = path.substr(dot + 1);
                if (layer == "roles") {
                    Json roles = r.fields.get("roles") ? *r.fields.get("roles") : Json::object();
                    roles.set(field, val);
                    r.fields.set("roles", roles);
                } else {
                    Json L = r.fields.get(layer) ? *r.fields.get(layer) : Json::object();
                    L.set(field, val);
                    r.fields.set(layer, L);
                }
                r.picks.push_back({si, path, text(val), from});
            }
            continue;
        }
        const std::string op = s.str("op");
        const std::vector<Param>* ps = paramsOf(op);
        if (!ps) {
            r.why = "steps[" + std::to_string(i) + "]: \"" + op + "\" is no op of the executor";
            return r;
        }
        Json out = Json::object();
        out.set("op", Json::string(op));
        if (s.str("name").empty()) out.set("name", Json::string(r.id + (steps->items.size() > 1 ? " " + std::to_string(i + 1) : std::string())));
        for (const auto& [k, v] : s.fields) {
            if (k == "op" || k == "state" || k == "fit" || (!k.empty() && k[0] == '_')) continue;
            const auto it = std::find_if(ps->begin(), ps->end(), [&](const Param& p) { return p.key == k; });
            if (k == "seed" && v.isString() && v.s == "auto") {
                const int sd = autoSeed(r.id, seed, si, k);
                out.set(k, Json::number(sd));
                r.picks.push_back({si, k, std::to_string(sd), "auto"});
                continue;
            }
            if (it != ps->end() && it->kind == "object" && v.isObject()) {
                Json o = Json::object();
                for (const auto& [k2, v2] : v.fields) {
                    const auto q = std::find_if(subParams(k).begin(), subParams(k).end(), [&](const Param& p) { return p.key == k2; });
                    if (k2 == "seed" && v2.isString() && v2.s == "auto") {
                        const int sd = autoSeed(r.id, seed, si, k + "." + k2);
                        o.set(k2, Json::number(sd));
                        r.picks.push_back({si, k + "." + k2, std::to_string(sd), "auto"});
                        continue;
                    }
                    auto g = streamFor(r.id, seed, si, k + "." + k2);
                    std::string from;
                    const bool listKind = q != subParams(k).end() && (q->kind == "list" || ((q->kind == "bays" || q->kind == "widths") && !isChoice(v2)));
                    Json val = listKind ? v2 : draw(v2, g, q != subParams(k).end() && q->kind == "integer", from);
                    o.set(k2, val);
                    if (!from.empty()) r.picks.push_back({si, k + "." + k2, text(val), from});
                }
                out.set(k, o);
                continue;
            }
            const bool listKind = it != ps->end() && (it->kind == "list" || ((it->kind == "bays" || it->kind == "widths") && !isChoice(v)));
            auto g = streamFor(r.id, seed, si, k);
            std::string from;
            Json val = listKind ? v : draw(v, g, it != ps->end() && it->kind == "integer", from);
            if (val.isString() && it != ps->end() && it->kind == "word" && !it->words.empty()) val.s = lower(val.s);
            out.set(k, val);
            if (auto fn = fitNote.find(k); fn != fitNote.end()) from += " (" + fn->second + ")";
            if (!from.empty()) r.picks.push_back({si, k, text(val), from});
        }
        // the state block, in the executor's form (the states' ranges are drawn unit by unit by the executor)
        if (const Json* sb = s.get("state")) {
            const auto su = stateUses().find(op);
            if (su == stateUses().end() || !sb->isObject() || !sb->get("states") || !sb->get("states")->isArray()) {
                r.why = "steps[" + std::to_string(i) + "].state: " + op + " takes no state block";
                return r;
            }
            const std::string tiers = tiersText(*sb->get("states"), su->second.valueKey);
            int sd = 0;
            if (const Json* x = sb->get("seed"); x && x->isNumber()) sd = int(x->n);
            else sd = autoSeed(r.id, seed, si, "state");
            if (op == "awnings") {
                out.set("drop", Json::string(tiers));
                r.picks.push_back({si, "drop", tiers, "state"});
                if (const Json* sy = sb->get("sync")) {
                    const double p = sy->isObject() ? sy->num("p", 0.8) : sy->n;
                    out.set("pair_sync", Json::number(p));
                    r.picks.push_back({si, "pair_sync", num(p), "state"});
                }
                out.set("seed", Json::number(sd));
                r.picks.push_back({si, "seed", std::to_string(sd), "state"});
            } else if (op == "stick_lattice") {
                Json sh = out.get("shutters") ? *out.get("shutters") : Json::object();
                sh.set("states", Json::string(tiers));
                sh.set("seed", Json::number(sd));
                out.set("shutters", sh);
                r.picks.push_back({si, "shutters.states", tiers, "state"});
                r.picks.push_back({si, "shutters.seed", std::to_string(sd), "state"});
            }
        }
        r.ops.push(out);
    }
    r.ok = true;
    return r;
}

Resolved resolve(const std::string& id, int seed, const Json& overrides) { return resolve(id, seed, overrides, MassSize{}); }

Resolved resolve(const std::string& id, int seed, const Json& overrides, const MassSize& size)
{
    const Json* e = entry(id);
    if (!e) {
        Resolved r;
        r.why = "no design move \"" + id + "\"";
        return r;
    }
    return resolve(*e, seed, overrides, size);
}

bool applyTo(const Json& style, const Resolved& r, Json& out, std::string& why)
{
    if (!r.ok) return why = r.why, false;
    Json s = style;
    deepMerge(s, r.fields);
    for (const Json& op : r.ops.items) {
        Json next;
        if (!mv::withMove(s, op, next, why)) return false;
        s = std::move(next);
    }
    const std::vector<std::string> errs = st::validate(s);
    if (!errs.empty()) {
        why = listOf(errs, "; ");
        return false;
    }
    out = std::move(s);
    return true;
}

Json asStyle(const Resolved& r, const std::string& parent, const std::string& id)
{
    Json s = Json::object();
    s.set("id", Json::string(id.empty() ? "move-" + r.id : id));
    s.set("parent", Json::string(parent));
    Json about = Json::object();
    const Json* e = entry(r.id);
    about.set("name", Json::string((e ? e->str("name", r.id) : r.id) + " (design move, seed " + std::to_string(r.seed) + ")"));
    about.set("name_zh", Json::string((e ? e->str("name_zh", r.id) : r.id) + "（手法，种子 " + std::to_string(r.seed) + "）"));
    s.set("about", about);
    deepMerge(s, r.fields);
    Json moves = Json::object();
    moves.set("ops", r.ops);
    s.set("moves", moves);
    return s;
}

// ---- checks

namespace {

bool kindIs(const std::string& kind, const std::string& want) { return !want.empty() && kind.rfind(want, 0) == 0; }

const ON_Brep* brepOf(const PieceView& p) { return p.geometry ? ON_Brep::Cast(p.geometry.get()) : nullptr; }

ON_BoundingBox massBox(const std::vector<PieceView>& pieces, const std::vector<std::shared_ptr<const ON_Geometry>>& masses)
{
    ON_BoundingBox bb;
    for (const auto& m : masses)
        if (m) bb.Union(m->BoundingBox());
    if (!bb.IsValid())
        for (const auto& p : pieces)
            if (p.part == "slab" && p.kind.empty() && p.geometry) bb.Union(p.geometry->BoundingBox());
    return bb;
}

// Card 74C1: a brep's surface area by its loops' polygons (Building Rules' pieces have planar faces and straight edges;
// a curved face counts by its edges' corners).
double planarArea(const ON_Brep& b)
{
    double total = 0;
    for (int li = 0; li < b.m_L.Count(); ++li) {
        const ON_BrepLoop& L = b.m_L[li];
        ON_3dVector n(0, 0, 0);
        std::vector<ON_3dPoint> pts;
        for (int k = 0; k < L.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[L.m_ti[k]];
            if (t.m_ei < 0) continue;
            const ON_BrepEdge& e = b.m_E[t.m_ei];
            const int vi = t.m_bRev3d ? e.m_vi[1] : e.m_vi[0];
            if (vi >= 0) pts.push_back(b.m_V[vi].point);
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            const ON_3dPoint& p = pts[i];
            const ON_3dPoint& q = pts[(i + 1) % pts.size()];
            n.x += (p.y - q.y) * (p.z + q.z), n.y += (p.z - q.z) * (p.x + q.x), n.z += (p.x - q.x) * (p.y + q.y);
        }
        total += (L.m_type == ON_BrepLoop::inner ? -0.5 : 0.5) * n.Length();
    }
    return total;
}

// Card 74C2: how much of a facade the pieces of one kind cover, and in how many separate stretches. Each piece goes to
// the side of the mass's box it stands nearest (W E S N) and covers its box's shadow on that side (a grid of 120 by 60
// cells a side). share: the most-covered side's covered share; runs: the separate covered stretches along that side.
bool facadeCover(const std::vector<PieceView>& pieces, const ON_BoundingBox& mb, const std::string& kind, double& share, int& runs, std::string& why)
{
    if (!mb.IsValid()) return why = "no mass to measure from", false;
    const int NC = 120, NR = 60;
    std::array<std::vector<char>, 4> grid;
    for (auto& g : grid) g.assign(size_t(NC * NR), 0);
    std::array<bool, 4> any{};
    const double zl = mb.m_min.z, zh = mb.m_max.z;
    if (zh - zl <= 0) return why = "a flat mass", false;
    for (const auto& p : pieces) {
        if (!p.geometry || !kindIs(p.kind, kind)) continue;
        const ON_BoundingBox bb = p.geometry->BoundingBox();
        const ON_3dPoint c = bb.Center();
        const double d[4] = {std::fabs(c.x - mb.m_min.x), std::fabs(c.x - mb.m_max.x), std::fabs(c.y - mb.m_min.y), std::fabs(c.y - mb.m_max.y)};
        const int side = int(std::min_element(d, d + 4) - d);
        const bool alongX = side >= 2;
        const double a0 = alongX ? mb.m_min.x : mb.m_min.y, a1 = alongX ? mb.m_max.x : mb.m_max.y;
        if (a1 - a0 <= 0) continue;
        const double s0 = std::clamp(alongX ? bb.m_min.x : bb.m_min.y, a0, a1), s1 = std::clamp(alongX ? bb.m_max.x : bb.m_max.y, a0, a1);
        const double z0 = std::clamp(bb.m_min.z, zl, zh), z1 = std::clamp(bb.m_max.z, zl, zh);
        if (s1 <= s0 || z1 <= z0) continue;
        const int c0 = int(std::floor((s0 - a0) / (a1 - a0) * NC)), c1 = int(std::ceil((s1 - a0) / (a1 - a0) * NC));
        const int r0 = int(std::floor((z0 - zl) / (zh - zl) * NR)), r1 = int(std::ceil((z1 - zl) / (zh - zl) * NR));
        for (int r = std::max(0, r0); r < std::min(NR, r1); ++r)
            for (int q = std::max(0, c0); q < std::min(NC, c1); ++q) grid[size_t(side)][size_t(r * NC + q)] = 1;
        any[size_t(side)] = true;
    }
    int best = -1;
    double bestShare = 0;
    for (int s = 0; s < 4; ++s) {
        if (!any[size_t(s)]) continue;
        const double sh = double(std::count(grid[size_t(s)].begin(), grid[size_t(s)].end(), 1)) / (NC * NR);
        if (best < 0 || sh > bestShare) best = s, bestShare = sh;
    }
    if (best < 0) return why = "no pieces of kind \"" + kind + "\" on a facade", false;
    share = bestShare;
    runs = 0;
    bool was = false;
    for (int q = 0; q < NC; ++q) {
        bool on = false;
        for (int r = 0; r < NR && !on; ++r) on = grid[size_t(best)][size_t(r * NC + q)] != 0;
        if (on && !was) ++runs;
        was = on;
    }
    return true;
}

// The awnings' drops panel by panel: each closed piece of fabric's height; the boxes count the panels (a rolled-up one
// has a box but no fabric).
bool awningVariety(const std::vector<PieceView>& pieces, double metre, double& value, std::string& why)
{
    std::vector<double> drops;
    int boxes = 0;
    for (const auto& p : pieces) {
        const ON_Brep* br = brepOf(p);
        if (!br) continue;
        const bool fabric = p.part == "canopy" && kindIs(p.kind, "awning");
        const bool box = p.part == "frame" && p.kind == "awning-box";
        if (!fabric && !box) continue;
        ON_SimpleArray<ON_Brep*> parts;
        const int n = br->GetConnectedComponents(parts, false);
        if (n == 0) {  // one piece only
            if (box) ++boxes;
            if (fabric) {
                const ON_BoundingBox bb = br->BoundingBox();
                drops.push_back((bb.m_max.z - bb.m_min.z) / metre);
            }
        }
        if (box) boxes += parts.Count();
        for (int i = 0; i < parts.Count(); ++i) {
            if (fabric) {
                const ON_BoundingBox bb = parts[i]->BoundingBox();
                drops.push_back((bb.m_max.z - bb.m_min.z) / metre);
            }
            delete parts[i];
        }
    }
    if (boxes == 0) return why = "no awnings", false;
    drops.resize(size_t(std::max<int>(boxes, int(drops.size()))), 0.0);
    double mean = 0;
    for (double d : drops) mean += d;
    mean /= double(drops.size());
    if (mean <= 0) return value = 0, true;
    double var = 0;
    for (double d : drops) var += (d - mean) * (d - mean);
    value = std::sqrt(var / double(drops.size())) / mean;
    return true;
}

// The checks on any building's pieces; `storeyAreas` each storey's floor area (empty: floor_spread is not measured).
std::vector<CheckResult> checksOn(const Json& e, const std::vector<PieceView>& pieces, const std::map<int, double>& storeyAreas,
                                  const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre)
{
    std::vector<CheckResult> out;
    const Json* ck = e.get("check");
    if (!ck || !ck->isArray()) return out;
    if (!(metre > 0)) metre = 1;
    // the architecture's measures, through style_fit with these checks as the criteria
    fit::Building fb;
    bool fbMade = false;
    auto fitBuilding = [&]() -> const fit::Building& {
        if (fbMade) return fb;
        fbMade = true;
        fb.masses = masses;
        fb.metre = metre;
        fb.tol = 0.001 * metre;
        for (const auto& p : pieces) {
            if (!p.geometry) continue;
            fit::Part fp;
            fp.geometry = p.geometry;
            fp.part = p.part;
            fp.kind = p.kind;
            fp.storey = p.storey;
            fb.parts.push_back(std::move(fp));
        }
        return fb;
    };
    const ON_BoundingBox mb = massBox(pieces, masses);
    const MassSize size = massSizeOf(masses, metre);
    for (const Json& c0 : ck->items) {
        // card 74D: a check's fit sets its min from the mass ({"of": "long", "share": 0.07}), as the steps' fit draws
        Json c = c0;
        if (const Json* f = c0.get("fit"); f && f->isObject() && size.known())
            if (const double dim = size.of(f->str("of")); dim > 0 && f->get("share") && f->get("share")->isNumber()) {
                double mn = f->get("share")->n * dim;
                if (const Json* lo = f->get("min"); lo && lo->isNumber()) mn = std::max(mn, lo->n);
                if (const Json* hi = f->get("max"); hi && hi->isNumber()) mn = std::min(mn, hi->n);
                c.set("min", Json::number(round2(mn)));
            }
        CheckResult r;
        r.measure = c.str("measure");
        r.what = c.str("what_zh", c.str("what"));
        const std::string kind = c.str("kind");
        std::string why;
        bool ok = false;
        double v = 0;
        if (r.measure == "kind_count") {
            for (const auto& p : pieces)
                if (const ON_Brep* br = brepOf(p); br && br->m_F.Count() > 0 && kindIs(p.kind, kind)) v += 1;
            ok = true;
        } else if (r.measure == "reach_out") {
            if (!mb.IsValid()) why = "no mass to measure from";
            else {
                for (const auto& p : pieces) {
                    if (!p.geometry || !kindIs(p.kind, kind)) continue;
                    const ON_BoundingBox bb = p.geometry->BoundingBox();
                    const double d = std::max({mb.m_min.x - bb.m_min.x, bb.m_max.x - mb.m_max.x, mb.m_min.y - bb.m_min.y, bb.m_max.y - mb.m_max.y});
                    v = std::max(v, d / metre);
                }
                ok = true;
            }
        } else if (r.measure == "rise_over_roof") {
            if (!mb.IsValid()) why = "no mass to measure from";
            else {
                // card 74D: over the building's own roof (its storeys need not add up to the mass's height: a 16.8 m
                // mass may get a roof at 15.9 m), else over the mass's top
                double roofZ = -1e300;
                for (const auto& p : pieces)
                    if (p.geometry && p.part == "roof" && p.kind == "roof") roofZ = std::max(roofZ, p.geometry->BoundingBox().m_max.z);
                if (roofZ < -1e299) roofZ = mb.m_max.z;
                for (const auto& p : pieces) {
                    if (!p.geometry) continue;
                    if (!kind.empty() ? !kindIs(p.kind, kind) : (p.part == "wall" && (p.kind.empty() || p.kind == "wall" || p.kind == "parapet"))) continue;
                    v = std::max(v, (p.geometry->BoundingBox().m_max.z - roofZ) / metre);
                }
                ok = true;
            }
        } else if (r.measure == "region_share" || r.measure == "bay_alternation") {  // card 74C2
            double share = 0;
            int runs = 0;
            ok = facadeCover(pieces, mb, kind, share, runs, why);
            v = r.measure == "region_share" ? round2(share) : double(runs);
        } else if (r.measure == "awning_variety") {
            ok = awningVariety(pieces, metre, v, why);
        } else if (r.measure == "existing_share") {
            // card 74C1: the walls' and glass's surface area by role
            double oldA = 0, all = 0;
            for (const auto& p : pieces) {
                if (p.role != "existing" && p.role != "new") continue;
                if (p.part != "wall" && p.part != "glass") continue;
                const ON_Brep* br = brepOf(p);
                if (!br) continue;
                const double a = planarArea(*br);
                all += a;
                if (p.role == "existing") oldA += a;
            }
            if (all > 0) v = oldA / all, ok = true;
            else why = "no old and new parts (tag a mass existing: name_object add_tags=[\"existing\"])";
        } else if (r.measure == "joint_gap") {
            bool roles = false;
            for (const auto& p : pieces) {
                if (!p.role.empty()) roles = true;
                v = std::max(v, p.joint);
            }
            if (roles) ok = true;
            else why = "no old and new parts (tag a mass existing)";
        } else if (r.measure == "floor_spread") {
            double lo = 1e300, hi = 0;
            for (const auto& [k, a] : storeyAreas) {
                if (a <= 0) continue;
                lo = std::min(lo, a), hi = std::max(hi, a);
            }
            if (hi > 0) v = 1 - lo / hi, ok = true;
            else why = "no storeys";
        } else {
            Json style = Json::object(), rec = Json::object(), crit = Json::array();
            Json one = Json::object();
            one.set("measure", Json::string(r.measure));
            for (const char* k : {"min", "max"})
                if (const Json* x = c.get(k)) one.set(k, *x);
            crit.push(one);
            rec.set("criteria", crit);
            style.set("recognition", rec);
            const dn::form::FitResult f = fit::fit(fitBuilding(), style);
            if (!f.rows.empty() && f.rows[0].measured) {
                v = f.rows[0].value;
                ok = true;
            } else {
                why = !f.rows.empty() ? f.rows[0].miss : f.error.empty() ? "not measured" : f.error;
            }
        }
        r.measured = ok;
        r.value = v;
        if (!ok) {
            r.miss = why;
        } else {
            r.pass = true;
            if (const Json* m = c.get("min"); m && m->isNumber() && v < m->n - 1e-9) r.pass = false, r.miss = num(v) + ", needs at least " + num(m->n);
            if (const Json* m = c.get("max"); m && m->isNumber() && v > m->n + 1e-9) r.pass = false, r.miss = num(v) + ", needs at most " + num(m->n);
        }
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace

std::vector<CheckResult> checks(const Json& e, const bld::Building& b, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre)
{
    std::vector<PieceView> pieces;
    pieces.reserve(b.pieces.size());
    for (const auto& p : b.pieces) {
        if (!p.brep) continue;
        PieceView v;
        v.part = bld::partName(p.part);
        v.kind = p.kind;
        v.storey = p.storey;
        // not owned: the building outlives the checks
        v.geometry = std::shared_ptr<const ON_Geometry>(std::shared_ptr<const ON_Geometry>(), p.brep.get());
        v.area = p.area;
        pieces.push_back(std::move(v));
    }
    std::map<int, double> areas;
    for (size_t i = 0; i < b.storeys.size(); ++i) areas[int(i)] = b.storeys[i].plan.area();
    return checksOn(e, pieces, areas, masses, metre);
}

std::vector<CheckResult> checks(const Json& e, const std::vector<PieceView>& pieces, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre)
{
    // each storey's floor area: its floors' (the node gives them their area)
    std::map<int, double> areas;
    for (const auto& p : pieces)
        if (p.part == "floor" && p.area > 0) areas[p.storey] += p.area;
    return checksOn(e, pieces, areas, masses, metre);
}

}  // namespace dn::arch::design_moves

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49A (docs/commands/arch_styles.md, docs/commands/batch49_styles.md): architectural styles as data. A style is a
// JSON object (data/arch_styles/<id>.json, or a text an AI writes) in layers: about, proportion, massing, plan,
// composition, elements, roof, materials, site; each layer optional, the format in data/arch_styles/schema.json. A style
// may name a parent and write only what differs. Styles mix: several with weights (numbers averaged, words from the
// heaviest), or a layer taken whole from one. The batch 45 nodes take a style's values as their defaults (Building
// Rules, Roof, Tiles); a value set on the node still wins. Plain C++, no Qt.

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/FormStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

namespace dn {
class Document;
}

namespace dn::arch::style {

using Json = dn::json::Value;

// Card 61A: the library itself (core/FormStyle.h); the functions below are its, for architecture.
const dn::style::Library& library();

// The layers in their order, and their Chinese names.
const std::vector<std::pair<std::string, std::string>>& layers();

// The format (data/arch_styles/schema.json).
const Json& schema();
// The built-in styles' ids, in name order.
std::vector<std::string> libraryIds();
// A built-in style as written (its own text, without its parent's); empty when there is none.
std::string libraryText(const std::string& id);

// Card 49F (docs/commands/arch_styles.md §12): styles outside the library. The open document's own (written by an AI or
// the user, kept in the file) and the user's saved ones (a folder in the settings folder) are found by name, resolved,
// inherited from and searched as the library's are; a library id cannot be taken. The app (and the MCP bridge, from the
// app's answer) hands each set over whole; the problems with the texts not taken come back ("not JSON", "no id", the
// first mistake). A set given again unchanged costs nothing.
using Origin = dn::style::Origin;  // card 61A: the shared style library's (core/FormStyle.h)
std::vector<std::string> setOwnStyles(Origin origin, const std::vector<std::string>& texts);
std::vector<std::string> ownStyleIds(Origin origin);
std::string ownStyleText(const std::string& id);  // as written; empty when it is no own style
Origin originOf(const std::string& nameOrId);      // Library also when there is no such style
// The library's ids, then the own styles' (find, stylesWithWork and the list look at all of them).
std::vector<std::string> allIds();

// What is wrong with a style as written, each naming the field and what may go there ("composition.ends: \"strong\" is
// not one of none, solid, piers"); empty when it is right. Keys starting with _ are notes, always allowed.
std::vector<std::string> validate(const Json& style);

// A style by id or name (either language, any case), or a style written as JSON text, checked and with its parents laid
// under it: the whole style. The chain of ids it inherits from is in "_chain" (itself first). False, with why, when it
// is not a style or is wrong.
bool resolve(const std::string& nameOrJson, Json& out, std::string& why);

// A mix: styles with weights and layers taken from one style.
using Mix = dn::style::Mix;
// Reads "classical 0.7, modernist 0.3; roof=chinese-courtyard" or JSON {"styles": [{"style": "classical", "weight":
// 0.7}, ...], "layers": {"roof": "chinese-courtyard"}}.
bool readMix(const std::string& text, Mix& out, std::string& why);
// The mixed style: numbers averaged by weight over the styles that have them (integers rounded), anything else from the
// heaviest style that has it; a layer named in layerFrom whole from that style. A base style (may be empty) takes what
// the weights leave of 1 (none when they add up to 1 or more: then it only fills what none of them writes).
bool mix(const Json& base, const Mix& m, Json& out, std::string& why);

// A style's every layer as text (for describe_style and the ArchStyle command), with where it sits in the library.
std::string describe(const Json& style);
// A short one-line summary.
std::string oneLine(const Json& style);

using Found = dn::style::Found;
// Styles by words (in names, keywords, summary, principles, architects, works), period, region, architect; best first.
std::vector<Found> find(const std::string& words, const std::string& period = {}, const std::string& region = {}, const std::string& architect = {},
                        int limit = 10);

// Card 49E: the library styles that list a representative work by this name (any case), the most specific first (an
// architect's period before the architect, the architect before the movement).
std::vector<std::string> stylesWithWork(const std::string& work);
// Lays a work's own features (about.works[].overrides) over a whole style; the name matched in any case. False when the
// style has no such work; names lists the works it has.
bool applyWork(Json& style, const std::string& work, std::string& names);

// ---- the style as node defaults

// Building Rules from a style: every rule the style sets, unless `handSet(input name)` says the node's own input was
// set ("Bay Width", "Roof" ...). Rules without a node input (composition, massing, colonnades, plinth) always.
void toRules(const Json& style, building::Rules& r, const std::function<bool(const std::string&)>& handSet);
// Card 65F: the building's own moves a style writes (entrance, ground and top, section, roof edge, group); toRules
// calls it last.
void toShapeRules(const Json& style, building::Rules& r);
// The material colour a style gives a part ("wall", "base", "glass", "frame", "roof", "column", "trim", "slab",
// "plinth", "balcony", "canopy", "core"); false when it gives none.
bool materialColour(const Json& style, const std::string& key, unsigned char rgb[3], double* transparency = nullptr);
// Card 73D: the style as the masses of `role` (heavy, light) take it: its roles.<role> laid over it (layer by layer,
// field by field; lists replaced). False when the style has nothing for that role (out untouched).
bool withRole(const Json& style, const std::string& role, Json& out);
// Card 73B: the wall material of one facade (side N E S W) from materials.wall_by_side; false when it names none.
bool sideMaterial(const Json& style, const std::string& side, unsigned char rgb[3], double* transparency = nullptr, std::string* name = nullptr);
// Card 65D: the material's name in that layer ("dark red hand-made brick"); empty when the style names none.
std::string materialName(const Json& style, const std::string& key);
// Card 65D: the style's words for an AI picture's materials, light and mood (materials.prompt); empty when it has none.
std::string materialsPrompt(const Json& style);
// Card 65D: the styles the document's buildings were made in (their pieces' user text "Arch.Style", most pieces first,
// at most `limit`), each as its name and its materials.prompt; styles with no prompt are left out. AI Render puts these
// words into its Materials blank.
struct StylePrompt {
    std::string id, name, prompt;
    size_t pieces = 0;
};
std::vector<StylePrompt> materialsPromptsIn(const dn::Document& doc, size_t limit = 3);
// A number in a layer (fallback when missing).
double number(const Json& style, const std::string& layer, const std::string& field, double fallback);
std::string text(const Json& style, const std::string& layer, const std::string& field, const std::string& fallback = {});

}  // namespace dn::arch::style

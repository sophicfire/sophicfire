// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61A (docs/commands/batch61_form_styles.md): styles as data, the part that does not belong to architecture. A
// style library is a set of JSON texts in layers, checked against a schema of the same writing (data/arch_styles/
// schema.json, data/form_styles/schema.json): a style may name a parent and write only what differs; it is checked when
// read and each mistake names the field and what may go there; styles mix by weight or take a layer whole from one;
// they are found by words, period, region and the people they refer to; a library has its built-in styles and the
// open document's and the user's own. Two libraries use it: architectural styles (core/arch/ArchStyle.h, card 49A, whose
// functions are thin wrappers over its library) and form languages (hard surface, organic hard surface, abstract
// sculpture: forms() below, data/form_styles/). Plain C++, no Qt.

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/nodes/Json.h"

namespace dn::style {

using Json = dn::json::Value;

// Where a style comes from: the library's built-in files, the open document (written by an AI or the user, kept in the
// file) or the user's saved ones (a folder in the settings folder).
enum class Origin { Library = 0, Document = 1, User = 2 };

// A mix: styles with weights and layers taken from one style.
struct Mix {
    std::vector<std::pair<std::string, double>> parts;  // style (name or JSON text), weight
    std::map<std::string, std::string> layerFrom;       // layer -> style
};

struct Found {
    std::string id, name, nameZh, summary, why;
    double score = 0;
    std::string kind;  // the library's kind ("arch", "form")
};

// What a library is: its kind, its layers, its texts (the schema among them, named "schema"), the about fields that
// name people (architects; designers and sculptors), the words its messages use.
struct LibrarySpec {
    std::string kind;    // "arch", "form"
    std::string thing;   // "style", "form language": in messages ("no style \"x\"", "a style has ...")
    std::string things;  // "styles", "form languages"
    std::vector<std::pair<std::string, std::string>> layers;  // name, Chinese name, in order
    std::vector<std::pair<std::string, std::string>> texts;   // file name (without .json), text
    std::vector<std::string> peopleFields;                     // about fields find matches as people ("architects")
    std::string schemaHint;   // where the format is told: "describe_style name=schema"
    std::string userFolder;   // the settings folder's folder for saved ones: "arch_styles"
    std::string layerNotSet;  // describe: what a layer left out means (" not set (45C's defaults by function)")
    std::string defaultId = "neutral";  // resolve("") gives it
    // Card 61D: after a mix of several styles is made (numbers averaged, the rest from the heaviest), the library may
    // add to it: form languages add the lighter languages' own operations after the heaviest's (else "three parts
    // mechanical" would add nothing that shows). `styles` heaviest first, with their shares of 1.
    std::function<void(const std::vector<std::pair<Json, double>>& styles, const Mix& mix, Json& out)> afterMix;
    // Card 74I: find's words read as terms (each a list of words that say the same; "@decade:1970" a decade), filler and
    // bare numbers left out. When set, find matches whole words (a plural is the same word; a Chinese word anywhere)
    // instead of any part of the text, and weighs each term by how rare it is across the styles.
    std::function<std::vector<std::vector<std::string>>(const std::string&)> queryTerms;
};

class Library {
public:
    explicit Library(LibrarySpec spec);

    const LibrarySpec& spec() const { return m_spec; }
    const std::vector<std::pair<std::string, std::string>>& layers() const { return m_spec.layers; }
    // The format (the schema text).
    const Json& schema() const { return m_schema; }
    // The built-in styles' ids, in name order.
    std::vector<std::string> libraryIds() const;
    // A built-in style as written (its own text, without its parent's); empty when there is none.
    std::string libraryText(const std::string& id) const;
    // A built-in style as written, parsed; nullptr when there is none.
    const Json* written(const std::string& id) const;

    // Styles outside the library (card 49F): the document's and the user's, each origin's set handed over whole. The
    // problems with the texts not taken come back ("not JSON", "no id", the first mistake). A set given again unchanged
    // costs nothing. A library id cannot be taken.
    std::vector<std::string> setOwnStyles(Origin origin, const std::vector<std::string>& texts);
    std::vector<std::string> ownStyleIds(Origin origin) const;
    std::string ownStyleText(const std::string& id) const;  // as written; empty when it is no own style
    Origin originOf(const std::string& nameOrId) const;     // Library also when there is no such style
    // The library's ids, then the own styles'.
    std::vector<std::string> allIds() const;
    // The id a name (either language, any case, an alias, dashes as spaces) stands for; empty when none.
    std::string idByName(const std::string& name) const;

    // What is wrong with a style as written, each naming the field and what may go there; empty when it is right.
    // Keys starting with _ are notes, always allowed.
    std::vector<std::string> validate(const Json& style) const;
    // A style by id or name, or written as JSON text, checked and with its parents laid under it. "_chain" lists the ids it
    // inherits from (itself first). False, with why, when it is not a style or is wrong.
    bool resolve(const std::string& nameOrJson, Json& out, std::string& why) const;
    // Reads "a 0.7, b 0.3; layer=c" or JSON {"styles": [{"style": "a", "weight": 0.7}], "layers": {"layer": "c"}}.
    bool readMix(const std::string& text, Mix& out, std::string& why) const;
    // The mixed style: numbers averaged by weight over the styles that have them (integers rounded), anything else from
    // the heaviest that has it; a layer named in layerFrom whole from that style. A base style (may be empty) takes what
    // the weights leave of 1.
    bool mix(const Json& base, const Mix& m, Json& out, std::string& why) const;

    // A short one-line summary.
    std::string oneLine(const Json& style) const;
    // Where a style sits: its parent chain, a mix's parts, where an own style is kept, its children.
    std::string placeOf(const Json& style) const;
    // Every layer as text: "Style <one line>", where it sits, then each layer's fields (lists one item a line). `extra`
    // may add lines after a layer (architecture names its components).
    std::string describe(const Json& style, const std::function<void(const std::string& layer, const Json* l, std::ostream& o)>& extra = {}) const;

    // Styles by words (names, keywords, summary, principles, people, works), period, region, person; best first.
    std::vector<Found> find(const std::string& words, const std::string& period = {}, const std::string& region = {},
                            const std::string& person = {}, int limit = 10) const;
    // The styles that list a representative work by this name (any case), the most specific first.
    std::vector<std::string> stylesWithWork(const std::string& work) const;

private:
    struct OwnSet {
        std::map<std::string, Json> own;           // id -> as written
        std::map<std::string, std::string> texts;  // id -> as written
        std::map<std::string, Origin> origin;
        std::set<std::string> ids[3];
    };
    LibrarySpec m_spec;
    Json m_schema;
    std::map<std::string, std::string> m_texts;  // id -> as written
    std::map<std::string, Json> m_own;           // id -> parsed
    mutable std::mutex m_ownMutex;
    std::shared_ptr<const OwnSet> m_ownSet = std::make_shared<OwnSet>();
    std::vector<std::string> m_ownTexts[3];
    std::vector<std::string> m_ownProblems[3];

    std::shared_ptr<const OwnSet> ownSet() const;
    bool writtenOf(const std::string& id, Json& out) const;
    bool resolveOwn(const Json& own, Json& out, std::string& why, std::vector<std::string>& chain) const;
    void checkValue(const Json& v, const Json& spec, const std::string& path, std::vector<std::string>& out) const;
    void checkFields(const Json& v, const Json& fields, const std::string& path, std::vector<std::string>& out) const;
    bool isPeriodOf(const std::string& id) const;
    // Card 74I: find with the spec's queryTerms (whole words, rare terms weigh more).
    std::vector<Found> findByTerms(const std::string& words, const std::string& period, const std::string& region, const std::string& person, int limit) const;
};

// ---- helpers every library uses
// A text or a number in a layer (fallback when missing).
std::string text(const Json& style, const std::string& layer, const std::string& field, const std::string& fallback = {});
double number(const Json& style, const std::string& layer, const std::string& field, double fallback);
// A layer of a style (nullptr when it is not a group).
const Json* layerOf(const Json& style, const std::string& layer);
// Lays a work's own changes (about.works[].overrides) over a whole style; the name matched in any case. False when the
// style has no such work; names lists the works it has.
bool applyWork(Json& style, const std::string& work, std::string& names);
// "#rrggbb".
bool isColour(const std::string& s);
// A value as plain text (lists with "; ", groups as "key value, ...").
std::string valueText(const Json& v);

// ---- card 61A: form languages (data/form_styles/; the format data/form_styles/schema.json)
// Hard surface, organic hard surface and abstract sculpture: ways of treating any shape (a block, a solid, a SubD, a
// thick curve), written as rules and an ordered list of operations (sequence.ops) that core/FormMoves.h runs with the
// existing commands, plus 3-5 checkable criteria (recognition.criteria) that core/StyleFit.h measures on the result.
// Lengths in a form language are shares of the shape's own size (scale-free): a fillet of 0.1 is a tenth of the
// shape's smallest dimension.
const Library& forms();
// Card 61D: the same library, for handing it the document's and the user's own languages (core/FormStyleOwn.h).
Library& formsMutable();
// A form language's every layer as text, with how to use it.
std::string describeForm(const Json& style);

// Card 61A: both kinds in one lookup. The library for "arch" or "form" (nullptr for another word); "arch" is
// registered by core/arch/ArchStyle.cpp at start-up (a getter: its styles are read when first asked).
const Library* libraryOf(const std::string& kind);
void registerLibrary(const std::string& kind, const Library& (*get)());
// The kind a name or JSON text resolves in: "form" when a form language has it, "arch" when an architectural style
// does, empty when neither (a name in both: the first of `prefer`, else arch).
std::string kindOf(const std::string& nameOrJson, const std::string& prefer = {});

}  // namespace dn::style

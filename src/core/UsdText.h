// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): USD's text format (.usda) read into prims, properties and metadata, as the
// file says them: nothing is composed or made here (core/UsdImport.h does that). Written from Pixar's public description
// of the text format; no USD library code is used.
//
//   layer      #usda 1.0, layer metadata in ( ), then prims
//   prim       def | over | class, a type (or none), "name", metadata in ( ), then { properties, child prims,
//              variantSet "name" = { "variant" { ... } ... } }
//   property   [custom] [uniform] type name = value ( metadata ); name.timeSamples = { time: value, ... };
//              name.connect = <path>; rel name = <path> | [<path>, ...]
//   value      numbers, tuples, arrays, "strings", <paths>, @assets@</path>, { dictionaries }, None, bare words
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace dn::usd {

struct Value {
    enum class Kind {
        None,
        Number,      // one number (`number`)
        Text,        // a string, a token or a bare word such as true (`text`)
        Path,        // <path> (`text`, without the brackets)
        Asset,       // @file@ (`text`), maybe with a prim path after it (`target`)
        Numbers,     // a tuple or an array of numbers or tuples, flat (`numbers`, `width` numbers to an element)
        Texts,       // an array of strings, tokens or paths (`texts`)
        List,        // an array of anything else (`items`): asset paths with their prim paths
        Dictionary,  // { type name = value ... } (`entries`)
        Blocked      // None: the value is said to be none
    };
    Kind kind = Kind::None;
    double number = 0;
    std::string text, target;
    std::vector<double> numbers;
    int width = 1;
    bool array = false;  // written in [ ]
    std::vector<std::string> texts;
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> entries;

    bool isTrue() const { return (kind == Kind::Number && number != 0) || (kind == Kind::Text && (text == "true" || text == "True")); }
    // The text of a string, token or path; "" otherwise.
    const std::string& word() const;
    // How many elements an array (or tuple list) has.
    size_t count() const { return kind == Kind::Numbers ? numbers.size() / size_t(width > 0 ? width : 1) : kind == Kind::Texts ? texts.size() : items.size(); }
    const Value* entry(const std::string& name) const;
};

struct Property {
    std::string type;  // "point3f[]", "rel"
    std::string name;  // "points", "material:binding", "xformOp:translate"
    bool custom = false, uniform = false;
    // Values are shared: a prim that is referenced many times is copied many times, its arrays are not.
    std::shared_ptr<const Value> value;                                  // its default value (null: none given)
    std::shared_ptr<const std::vector<std::pair<double, Value>>> samples;  // name.timeSamples
    std::vector<std::string> targets;  // a relationship's targets, or name.connect's sources (prim or property paths)
    std::vector<std::pair<std::string, Value>> meta;
    const Value* metaValue(const std::string& key) const;
};

struct Prim;
struct Variant {
    std::string name;
    std::shared_ptr<Prim> body;  // what the variant says of the prim: metadata, properties, children
};
struct VariantSet {
    std::string name;
    std::vector<Variant> variants;
};

struct Prim {
    std::string spec = "def";  // def, over, class
    std::string type, name;
    // Metadata in the order written. A key with a list word before it (prepend references = ...) is kept under the key
    // alone; what `delete` names is left out.
    std::vector<std::pair<std::string, Value>> meta;
    std::vector<Property> props;
    std::vector<Prim> kids;
    std::vector<VariantSet> variantSets;

    const Value* metaValue(const std::string& key) const;  // the first one written
    const Property* prop(const std::string& name) const;
    Property* prop(const std::string& name);
    const Prim* kid(const std::string& name) const;
    Prim* kid(const std::string& name);
};

struct Layer {
    std::vector<std::pair<std::string, Value>> meta;
    std::vector<Prim> roots;
    const Value* metaValue(const std::string& key) const;
    long long prims = 0;  // prims written in the file (children and variants' prims counted)
};

// Whether the bytes start as a USD text file does (#usda).
bool isText(const std::string& bytes);
// The file read. False with the reason and its line ("a bracket is not closed (line 12)"); `out` is then not to be used.
bool parseText(const std::string& text, Layer& out, std::string& error);

// The binary format (.usdc; core/UsdCrate.cpp), into the same.
bool isBinary(const std::string& bytes);
bool parseBinary(const std::string& bytes, Layer& out, std::string& error);

}  // namespace dn::usd

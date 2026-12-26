// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card IFC (docs/commands/ifc.md): the text of an IFC file. An .ifc file is an ISO 10303-21 exchange file: a header
// naming the schema (IFC2X3, IFC4, IFC4X3), then one line an entity, "#12=IFCWALL('2O2Fr$t4X7Zf8NOew3FLOH',$,'Wall',
// ...);", whose values are numbers, strings, enumerations (.T.), references to other entities (#7), lists, a missing
// value ($) and a value with its type's name (IFCLABEL('x')). Here: reading that text into entities, and the pieces
// writing needs (a string, a real number and an object's id as such a file spells them). What the entities mean is
// core/IfcRead.cpp's; nothing here knows the IFC schema. Written from the format's public description.

#include <string>
#include <unordered_map>
#include <vector>

#include "opennurbs.h"

namespace dn::ifc {

struct Value {
    enum class Kind { Null, Derived, Int, Real, String, Enum, Ref, List, Typed };
    Kind kind = Kind::Null;
    long long i = 0;          // Int; Ref: the entity's number
    double r = 0;             // Real
    std::string s;            // String (as UTF-8); Enum: its name without the dots; Typed: the type's name, upper case
    std::vector<Value> list;  // List; Typed: its one value

    bool isNull() const { return kind == Kind::Null || kind == Kind::Derived; }
    bool isRef() const { return kind == Kind::Ref; }
    bool isList() const { return kind == Kind::List; }
    // The value itself where it comes with its type's name (IFCLENGTHMEASURE(3.) is 3.).
    const Value& plain() const { return kind == Kind::Typed && !list.empty() ? list[0].plain() : *this; }
    double number(double fallback = 0) const;        // an integer or a real
    std::string text() const;                        // a string, or an enumeration's name; else empty
    bool truth(bool fallback) const;                 // .T. or .F.
    size_t size() const { return kind == Kind::List ? list.size() : 0; }
    const Value& at(size_t k) const;                 // a list's element; a missing value past its end
};

struct Entity {
    long long id = 0;
    std::string type;  // upper case, as the file has it: "IFCWALL"
    std::vector<Value> args;
    const Value& arg(size_t k) const;  // a missing value when the entity has fewer
    bool is(const char* t) const { return type == t; }
};

struct File {
    std::string schema;            // "IFC4", "IFC2X3" ... as FILE_SCHEMA names it
    std::string application;       // FILE_NAME's originating system, when given
    std::vector<Entity> entities;  // in the file's order
    std::unordered_map<long long, size_t> index;
    const Entity* find(long long id) const;
    const Entity* find(const Value& ref) const;  // null unless a reference to an entity the file has
};

// Reads the text. False with why: no ISO-10303-21 at its start, no schema, a data section that is not closed (the file
// was cut off) or a line that cannot be read.
bool parse(const std::string& text, File& out, std::string& why);

// ---- for writing
// A string's contents as such a file spells them (without the quotes): ' doubled, \ doubled, everything outside
// printable ASCII as \X2\....\X0\ (UTF-16) or \X4\........\X0\.
std::string encode(const std::string& utf8);
// What `encode` wrote, read back (also \S\ and \X\ of older files).
std::string decode(const std::string& raw);
// A real number: always with its point ("3.", "0.25", "1.E-05").
std::string real(double v);
// An object's id as IFC's 22 characters (the same id always gives the same characters).
std::string guid(const ON_UUID& id);
// Whether the text is such an id (22 characters of IFC's alphabet, the first one 0 to 3).
bool isGuid(const std::string& s);

}  // namespace dn::ifc

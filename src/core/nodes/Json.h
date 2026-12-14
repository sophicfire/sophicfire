// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A small JSON value, reader and writer for the node graph's file (docs/commands/nodes.md, section 4 item 10). The core
// has no Qt and no third-party JSON library; this covers what the graph needs: null, true/false, numbers, strings
// (UTF-8, \uXXXX escapes with surrogate pairs), arrays and objects (keys kept in the order written).

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dn::json {

struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> items;                          // Array
    std::vector<std::pair<std::string, Value>> fields;  // Object, in order

    Value() = default;
    static Value boolean(bool v);
    static Value number(double v);
    static Value string(std::string v);
    static Value array(std::vector<Value> v = {});
    static Value object();

    bool isNull() const { return kind == Kind::Null; }
    bool isObject() const { return kind == Kind::Object; }
    bool isArray() const { return kind == Kind::Array; }
    bool isNumber() const { return kind == Kind::Number; }
    bool isString() const { return kind == Kind::String; }
    bool isBool() const { return kind == Kind::Bool; }

    // Object fields: the one named so (nullptr when missing or not an object); set adds or replaces.
    const Value* get(const std::string& key) const;
    Value& set(const std::string& key, Value v);
    // Shorthands with a fallback when missing or of another kind.
    double num(const std::string& key, double fallback = 0) const;
    std::string str(const std::string& key, const std::string& fallback = {}) const;
    bool flag(const std::string& key, bool fallback = false) const;
    void push(Value v) { items.push_back(std::move(v)); }
};

// Reads JSON text; nothing (and `why`) when it is not valid JSON.
std::optional<Value> parse(const std::string& text, std::string* why = nullptr);
// Writes it out; `indent` > 0 puts each array item and field on its own line.
std::string write(const Value& v, int indent = 0);

}  // namespace dn::json

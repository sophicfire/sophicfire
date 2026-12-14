// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Logic and flow nodes (docs/commands/nodes.md, 节点 › 逻辑): switches combined, a switch or an index choosing which
// data goes on, and equality of any two values.
#include <cmath>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

NodeKind logic2(const char* key, const char* name, bool (*f)(bool, bool))
{
    NodeKind k = kind(key, name, "Logic");
    k.inputs = {in("A", Type::Boolean, boolean(false)), in("B", Type::Boolean, boolean(false))};
    k.outputs = {out("Result", Type::Boolean)};
    k.run = [f](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::boolean(f(yes(a.in[0]), yes(a.in[1]))));
        return true;
    };
    return k;
}

// Whether two values are the same: numbers (and integers and switches) by value, points and vectors within 1e-12,
// the rest by how they are written.
bool same(const Value& a, const Value& b)
{
    const auto x = convert(a, Type::Number), y = convert(b, Type::Number);
    const bool scalarA = a.asNumber() || a.asInteger() || a.asBoolean(), scalarB = b.asNumber() || b.asInteger() || b.asBoolean();
    if (scalarA && scalarB && x && y) {
        const double p = *x->asNumber(), q = *y->asNumber();
        return std::abs(p - q) <= 1e-12 * std::max({1.0, std::abs(p), std::abs(q)});
    }
    const ON_3dPoint* pa = a.asPoint();
    const ON_3dPoint* pb = b.asPoint();
    if (pa && pb) return pa->DistanceTo(*pb) <= 1e-12;
    if (a.asVector() && b.asVector()) return (*a.asVector() - *b.asVector()).Length() <= 1e-12;
    if (a.asGeometry() && b.asGeometry()) return a.asGeometry()->get() == b.asGeometry()->get();
    return a.type() == b.type() && toText(a) == toText(b);
}

}  // namespace

std::vector<NodeKind> logicKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(logic2("logic.and", "And", [](bool x, bool y) { return x && y; }));
    ks.push_back(logic2("logic.or", "Or", [](bool x, bool y) { return x || y; }));
    ks.push_back(logic2("logic.xor", "Exclusive Or", [](bool x, bool y) { return x != y; }));
    {
        NodeKind k = kind("logic.not", "Not", "Logic");
        k.inputs = {in("Value", Type::Boolean, boolean(false))};
        k.outputs = {out("Result", Type::Boolean)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::boolean(!yes(a.in[0])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("logic.equal", "Equality", "Logic");
        k.inputs = {in("A", Type::Any), in("B", Type::Any)};
        k.outputs = {out("Equal", Type::Boolean), out("Not Equal", Type::Boolean)};
        k.run = [](RunArgs& a, std::string&) {
            const bool s = same(a.in[0][0], a.in[1][0]);
            a.out[0].push_back(Value::boolean(s));
            a.out[1].push_back(Value::boolean(!s));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Item by item: a switch per item picks that item of If Yes or If No.
        NodeKind k = kind("logic.gate", "Gate", "Logic");
        k.inputs = {in("Switch", Type::Boolean, boolean(true)), in("If Yes", Type::Any), in("If No", Type::Any)};
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(a.in[yes(a.in[0]) ? 1 : 2][0]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Item by item: Index picks A, B, C or D (D past the end: an error for that item).
        NodeKind k = kind("logic.filter", "Choose", "Logic");
        k.inputs = {in("Index", Type::Integer, integer(0))};
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(in(n, Type::Any)));
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long i = integerOf(a.in[0]);
            if (i < 0 || i > 3 || a.in[size_t(i) + 1].empty()) {
                error = tr("Index %1 has no input to choose (0 is A, 3 is D).", i);
                return false;
            }
            a.out[0].push_back(a.in[size_t(i) + 1][0]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // A whole list goes on: the one Index chooses.
        NodeKind k = kind("logic.stream", "Choose List", "Logic");
        k.inputs = {in("Index", Type::Integer, integer(0))};
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(whole(n, Type::Any)));
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long i = integerOf(a.in[0]);
            if (i < 0 || i > 3) {
                error = tr("Index %1 has no input to choose (0 is A, 3 is D).", i);
                return false;
            }
            a.out[0] = a.in[size_t(i) + 1];
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // The other way round: the whole list goes out of the output Index chooses; the others stay empty.
        NodeKind k = kind("logic.route", "Route List", "Logic");
        k.inputs = {in("Index", Type::Integer, integer(0)), whole("List", Type::Any)};
        k.outputs = {out("A", Type::Any), out("B", Type::Any), out("C", Type::Any), out("D", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long i = integerOf(a.in[0]);
            if (i < 0 || i > 3) {
                error = tr("Index %1 has no output (0 is A, 3 is D).", i);
                return false;
            }
            a.out[size_t(i)] = a.in[1];
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib

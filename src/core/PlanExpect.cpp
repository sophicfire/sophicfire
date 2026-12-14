// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/PlanExpect.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace dn {

namespace {

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string triple(const double* v) { return num(v[0]) + " x " + num(v[1]) + " x " + num(v[2]); }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::optional<std::vector<double>> three(const json::Value& v)
{
    if (!v.isArray() || v.items.size() != 3) return std::nullopt;
    std::vector<double> out;
    for (const json::Value& x : v.items) {
        if (!x.isNumber()) return std::nullopt;
        out.push_back(x.n);
    }
    return out;
}

}  // namespace

const std::vector<std::string>& planExpectFields()
{
    static const std::vector<std::string> f = {"new", "changed", "removed", "id", "kind", "closed", "valid",
                                               "size", "min", "max", "volume", "area", "tol"};
    return f;
}

std::vector<std::string> planExpectMismatches(const json::Value& expect, const PlanStepFacts& facts)
{
    std::vector<std::string> out;
    if (!expect.isObject()) {
        out.push_back("expect is an object, e.g. {\"new\": 1, \"kind\": \"Brep\", \"size\": [40, 20, 6]}");
        return out;
    }
    const json::Value* tolV = expect.get("tol");
    const double tol = tolV && tolV->isNumber() && tolV->n >= 0 ? tolV->n : 0.01;
    if (tolV && !(tolV->isNumber() && tolV->n >= 0)) out.push_back("tol: a number not below 0");

    const std::vector<PlanObjectFacts>& objs = facts.targets;
    // The box round them all.
    bool any = false;
    double mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    for (const PlanObjectFacts& o : objs) {
        if (!o.hasBox) continue;
        for (int i = 0; i < 3; ++i) {
            mn[i] = any ? std::min(mn[i], o.min[i]) : o.min[i];
            mx[i] = any ? std::max(mx[i], o.max[i]) : o.max[i];
        }
        any = true;
    }
    const std::string none = "no object to check (the step made and changed none)";

    for (const auto& [key, v] : expect.fields) {
        if (key == "tol" || key == "id") continue;
        if (key == "new" || key == "changed" || key == "removed") {
            const int have = key == "new" ? facts.made : key == "changed" ? facts.changed : facts.removed;
            if (!v.isNumber()) out.push_back(key + ": a count");
            else if (have != int(std::lround(v.n))) out.push_back(key + ": " + std::to_string(have) + ", wanted " + num(v.n));
            continue;
        }
        if (key == "kind") {
            if (!v.isString()) {
                out.push_back("kind: a kind's name (Brep, Extrusion, Mesh, SubD, NurbsCurve ...)");
                continue;
            }
            if (objs.empty()) {
                out.push_back("kind: " + none);
                continue;
            }
            for (const PlanObjectFacts& o : objs)
                if (lower(o.kind) != lower(v.s)) out.push_back("kind: id " + std::to_string(o.id) + " is " + o.kind + ", wanted " + v.s);
            continue;
        }
        if (key == "closed" || key == "valid") {
            if (!v.isBool()) {
                out.push_back(key + ": true or false");
                continue;
            }
            if (objs.empty()) {
                out.push_back(key + ": " + none);
                continue;
            }
            for (const PlanObjectFacts& o : objs) {
                const std::optional<bool>& have = key == "closed" ? o.closed : o.valid;
                if (!have) out.push_back(key + ": id " + std::to_string(o.id) + " (" + o.kind + ") has no " + key + " to tell");
                else if (*have != v.b) out.push_back(key + ": id " + std::to_string(o.id) + " is " + (*have ? "" : "not ") + key + ", wanted " + (v.b ? "" : "not ") + key);
            }
            continue;
        }
        if (key == "size" || key == "min" || key == "max") {
            const auto want = three(v);
            if (!want) {
                out.push_back(key + ": three numbers [x, y, z]");
                continue;
            }
            if (!any) {
                out.push_back(key + ": " + none);
                continue;
            }
            double have[3];
            for (int i = 0; i < 3; ++i) have[i] = key == "size" ? mx[i] - mn[i] : key == "min" ? mn[i] : mx[i];
            bool off = false;
            for (int i = 0; i < 3; ++i) off = off || std::abs(have[i] - (*want)[i]) > tol;
            if (off) out.push_back(key + ": " + triple(have) + ", wanted " + triple(want->data()) + " (tol " + num(tol) + ")");
            continue;
        }
        if (key == "volume" || key == "area") {
            if (!v.isNumber()) {
                out.push_back(key + ": a number");
                continue;
            }
            if (objs.empty()) {
                out.push_back(key + ": " + none);
                continue;
            }
            double sum = 0;
            bool missing = false;
            for (const PlanObjectFacts& o : objs) {
                const std::optional<double>& have = key == "volume" ? o.volume : o.area;
                if (!have) {
                    out.push_back(key + ": id " + std::to_string(o.id) + " (" + o.kind + ") has no " + key +
                                  (key == "volume" ? " (not closed)" : ""));
                    missing = true;
                } else {
                    sum += *have;
                }
            }
            const double allowed = std::max(tol, 0.001 * std::abs(v.n));
            if (!missing && std::abs(sum - v.n) > allowed) out.push_back(key + ": " + num(sum) + ", wanted " + num(v.n) + " (within " + num(allowed) + ")");
            continue;
        }
        std::string known;
        for (const std::string& f : planExpectFields()) known += (known.empty() ? "" : ", ") + f;
        out.push_back("unknown expect field '" + key + "' (known: " + known + ")");
    }
    return out;
}

std::optional<std::pair<int, int>> planIdReference(const std::string& text)
{
    if (text.size() < 2 || text[0] != '$') return std::nullopt;
    size_t i = 1;
    auto digits = [&](int& v) {
        const size_t from = i;
        long long n = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) && i - from < 6) n = n * 10 + (text[i++] - '0');
        v = int(n);
        return i > from;
    };
    int call = 0, index = 0;
    if (!digits(call) || call < 1) return std::nullopt;
    if (i < text.size()) {
        if (text[i] != '.') return std::nullopt;
        ++i;
        if (!digits(index)) return std::nullopt;
    }
    if (i != text.size()) return std::nullopt;
    return std::pair{call, index};
}

json::Value planResolveReferences(const json::Value& args, const std::vector<std::vector<long long>>& made, std::string* why)
{
    if (args.isString()) {
        const auto ref = planIdReference(args.s);
        if (!ref) return args;
        const auto [call, index] = *ref;
        if (call > int(made.size())) {
            if (why && why->empty()) *why = args.s + ": call " + std::to_string(call) + " has not run before this one";
            return args;
        }
        const std::vector<long long>& ids = made[size_t(call - 1)];
        if (index >= int(ids.size())) {
            if (why && why->empty())
                *why = args.s + ": call " + std::to_string(call) + " made " + std::to_string(ids.size()) + " new object" +
                       (ids.size() == 1 ? "" : "s") + (ids.empty() ? "" : " ($" + std::to_string(call) + " to $" + std::to_string(call) + "." + std::to_string(ids.size() - 1) + ")");
            return args;
        }
        return json::Value::number(double(ids[size_t(index)]));
    }
    json::Value out = args;
    for (auto& field : out.fields)
        if ((field.first == "command" || field.first == "text") && field.second.isString() && !planIdReference(field.second.s))
            field.second.s = planResolveWords(field.second.s, made, why);
    for (json::Value& item : out.items) item = planResolveReferences(item, made, why);
    for (auto& field : out.fields) field.second = planResolveReferences(field.second, made, why);
    return out;
}

std::string planResolveWords(const std::string& text, const std::vector<std::vector<long long>>& made, std::string* why)
{
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        if (std::isspace(static_cast<unsigned char>(text[i]))) {
            out += text[i++];
            continue;
        }
        size_t end = i;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        const std::string word = text.substr(i, end - i);
        const json::Value r = planResolveReferences(json::Value::string(word), made, why);
        out += r.isNumber() ? std::to_string((long long)r.n) : word;
        i = end;
    }
    return out;
}

}  // namespace dn

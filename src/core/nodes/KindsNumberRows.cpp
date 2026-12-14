// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 13): numbers for laying things out, category "Math".
// Stones graded along a band or window bays along a facade: a row shaped by a function, fitted to a total, snapped to
// the sizes there are (stone sizes, a module), made symmetric (core/NumberRows.h).
//
//   numbers.distribute  Shape, Count, From, To, Value, Seed -> Numbers, Sum
//   numbers.fit_sum     Numbers, Sum -> Numbers
//   numbers.snap        Numbers, Allowed, Mode, Sum -> Numbers, Total, Off
//   numbers.symmetric   Numbers, Shared Middle -> Numbers
#include <cmath>
#include <numeric>

#include "core/NumberRows.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace nr = dn::numbers;
constexpr const char* kCat = "Math";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Distribute Numbers"), QT_TRANSLATE_NOOP("DNURBS", "Fit Sum"),  QT_TRANSLATE_NOOP("DNURBS", "Snap Numbers"),
    QT_TRANSLATE_NOOP("DNURBS", "Symmetric Numbers"),  QT_TRANSLATE_NOOP("DNURBS", "Numbers"),  QT_TRANSLATE_NOOP("DNURBS", "Allowed"),
    QT_TRANSLATE_NOOP("DNURBS", "Total"),              QT_TRANSLATE_NOOP("DNURBS", "Off"),      QT_TRANSLATE_NOOP("DNURBS", "Shared Middle"),
    QT_TRANSLATE_NOOP("DNURBS", "From"),               QT_TRANSLATE_NOOP("DNURBS", "To"),       QT_TRANSLATE_NOOP("DNURBS", "Sum"),
};

std::vector<double> numbersIn(const Data& d)
{
    std::vector<double> v;
    for (const Value& x : d)
        if (const auto* n = x.asNumber()) v.push_back(*n);
        else if (const auto* i = x.asInteger()) v.push_back(double(*i));
    return v;
}

void putNumbers(RunArgs& a, size_t port, const std::vector<double>& v)
{
    for (double x : v) a.out[port].push_back(Value::number(x));
}

NodeKind distributeKind()
{
    NodeKind k = kind("numbers.distribute", "Distribute Numbers", kCat);
    k.inputs = {in("Shape", Type::Text, text("Gaussian")), in("Count", Type::Integer, integer(9)), in("From", Type::Number, num(1)),
                in("To", Type::Number, num(3)),           in("Value", Type::Number, num(0.5)),   in("Seed", Type::Integer, integer(1))};
    k.inputs[0].choices = [] {
        std::vector<std::pair<std::string, std::string>> v;
        for (const auto& n : nr::rowShapeNames()) v.push_back({n, n});
        return v;
    };
    k.outputs = {out("Numbers", Type::Number), out("Sum", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        nr::RowShape s;
        if (!nr::rowShapeNamed(words(a.in[0]), s)) return error = tr("Shape is Gaussian, SCurve, Arc, Sine, Midpoint or Linear."), false;
        const long long n = integerOf(a.in[1]);
        if (n < 1 || n > 100000) return error = tr("Count must be 1 to 100000."), false;
        const auto v = nr::distribute(s, int(n), number(a.in[2]), number(a.in[3]), number(a.in[4]), int(integerOf(a.in[5])));
        putNumbers(a, 0, v);
        a.out[1].push_back(Value::number(std::accumulate(v.begin(), v.end(), 0.0)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Count numbers shaped by a function, From at the ends and To at the peak (Distribute Numbers): Gaussian (a bump, Value its width), SCurve (From to To, Value its steepness), Arc, Sine (Value: more waves), Midpoint (random midpoint displacement, Value its roughness, seeded) or Linear. Graded stones along a band, window widths along a facade; then Fit Sum and Snap"));
    return k;
}

NodeKind fitSumKind()
{
    NodeKind k = kind("numbers.fit_sum", "Fit Sum", kCat);
    k.inputs = {whole("Numbers", Type::Number), in("Sum", Type::Number, num(100))};
    k.outputs = {out("Numbers", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        auto v = numbersIn(a.in[0]);
        if (v.empty()) return error = tr("Numbers: none given."), false;
        if (!nr::fitSum(v, number(a.in[1]))) return error = tr("The numbers add up to 0: they cannot be scaled to a sum."), false;
        putNumbers(a, 0, v);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The numbers scaled so they add up to Sum, keeping their proportions (Fit Sum): bays that fill a facade's width exactly, stones that fill a band's length"));
    return k;
}

NodeKind snapKind()
{
    NodeKind k = kind("numbers.snap", "Snap Numbers", kCat);
    k.inputs = {whole("Numbers", Type::Number), whole("Allowed", Type::Number), in("Mode", Type::Text, text("Nearest")), in("Sum", Type::Number, num(0))};
    k.inputs[2].choices = [] { return std::vector<std::pair<std::string, std::string>>{{"Nearest", "Nearest"}, {"Down", "Down"}, {"Up", "Up"}}; };
    k.outputs = {out("Numbers", Type::Number), out("Total", Type::Number), out("Off", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto v = numbersIn(a.in[0]), allowed = numbersIn(a.in[1]);
        if (v.empty()) return error = tr("Numbers: none given."), false;
        if (allowed.empty()) return error = tr("Allowed: give the values there are (stone sizes, a module's multiples)."), false;
        const std::string m = words(a.in[2]);
        const nr::SnapMode mode = m == "Down" ? nr::SnapMode::Down : m == "Up" ? nr::SnapMode::Up : nr::SnapMode::Nearest;
        const auto r = nr::snap(v, allowed, mode, std::max(0.0, number(a.in[3])));
        putNumbers(a, 0, r.values);
        a.out[1].push_back(Value::number(r.total));
        a.out[2].push_back(Value::number(r.off));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Each number moved to the nearest Allowed value, or the next below or above (Snap Numbers): standard stone sizes, a module's multiples, stock widths. With Sum above 0 values are then moved one allowed step at a time (those rounded most first) until the total is as near Sum as the allowed values let it be; Off is what is left over"));
    return k;
}

NodeKind symmetricKind()
{
    NodeKind k = kind("numbers.symmetric", "Symmetric Numbers", kCat);
    k.inputs = {whole("Numbers", Type::Number), in("Shared Middle", Type::Boolean, boolean(true))};
    k.outputs = {out("Numbers", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto v = numbersIn(a.in[0]);
        if (v.empty()) return error = tr("Numbers: none given."), false;
        putNumbers(a, 0, nr::symmetric(v, yes(a.in[1])));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The numbers followed by their mirror (Symmetric Numbers): a b c becomes a b c b a (Shared Middle) or a b c c b a. Half a graded row made whole, a facade's bays mirrored about its middle"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return std::vector<NodeKind>{distributeKind(), fitSumKind(), snapKind(), symmetricKind()}; });

}  // namespace
}  // namespace dn::nodes::kindlib

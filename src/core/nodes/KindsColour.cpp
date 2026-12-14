// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Colour nodes (batch 24 card M, docs/commands/mesh_display_nodes.md): a colour from channels in RGB, HSL, HSV, CMYK,
// CIE XYZ, L*a*b* and LCH, a colour split into channels, a swatch and a gradient. Colours are Colour values
// (NodeValue.h); the spaces are in ColourSpaces.h. Category "Display". Added with addKindSource.
#include <cmath>

#include "core/Tr.h"
#include "core/nodes/ColourSpaces.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace colours;

Data colourData(const ON_Color& c) { return {Value::colour(c)}; }

ON_Color colourIn(const Data& d)
{
    if (!d.empty())
        if (const ON_Color* c = d[0].asColour()) return *c;
    if (!d.empty())
        if (auto v = convert(d[0], Type::Colour); v && v->asColour()) return *v->asColour();
    return ON_Color(0, 0, 0);
}

bool numbers(const RunArgs& a, std::vector<double>& v, std::string& error)
{
    v.clear();
    for (const Data& d : a.in) {
        v.push_back(number(d));
        if (!finite(v.back(), error)) return false;
    }
    return true;
}

// A node making a colour from four numbers (the first is alpha).
NodeKind maker(const char* key, const char* name, std::vector<Port> ports, std::function<ON_Color(const std::vector<double>&)> f)
{
    NodeKind k = kind(key, name, "Display");
    k.inputs = std::move(ports);
    k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Colour"), Type::Colour)};
    k.run = [f](RunArgs& a, std::string& error) {
        std::vector<double> v;
        if (!numbers(a, v, error)) return false;
        a.out[0].push_back(Value::colour(f(v)));
        return true;
    };
    return k;
}

Port alphaPort(double d) { return in(QT_TRANSLATE_NOOP("DNURBS", "Alpha"), Type::Number, num(d)); }

NodeKind splitter(const char* key, const char* name, std::vector<const char*> names, std::function<std::array<double, 4>(const ON_Color&)> f)
{
    NodeKind k = kind(key, name, "Display");
    k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Colour"), Type::Colour, colourData(ON_Color(255, 128, 0)))};
    for (const char* n : names) k.outputs.push_back(out(n, Type::Number));
    k.run = [f](RunArgs& a, std::string&) {
        const auto v = f(colourIn(a.in[0]));
        for (size_t i = 0; i < 4; ++i) a.out[i].push_back(Value::number(v[i]));
        return true;
    };
    return k;
}

// Our own preset gradients.
std::vector<std::pair<double, ON_Color>> preset(long long i)
{
    switch (i) {
    case 1: return {{0, ON_Color(0, 0, 0)}, {1, ON_Color(255, 255, 255)}};                                   // greys
    case 2: return {{0, ON_Color(220, 30, 30)}, {0.2, ON_Color(240, 200, 30)}, {0.4, ON_Color(40, 190, 70)},  // spectrum
                    {0.6, ON_Color(30, 190, 220)}, {0.8, ON_Color(50, 70, 220)}, {1, ON_Color(190, 50, 210)}};
    case 3: return {{0, ON_Color(12, 30, 80)}, {0.5, ON_Color(30, 150, 160)}, {1, ON_Color(235, 250, 245)}};  // sea
    case 4: return {{0, ON_Color(250, 140, 30)}, {1, ON_Color(110, 40, 160)}};                                // dusk
    default: return {{0, ON_Color(40, 60, 200)}, {0.25, ON_Color(40, 180, 230)}, {0.5, ON_Color(60, 190, 80)}, // heat
                     {0.75, ON_Color(245, 210, 40)}, {1, ON_Color(220, 40, 30)}};
    }
}

std::vector<NodeKind> colourKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("colour.swatch", QT_TRANSLATE_NOOP("DNURBS", "Colour Swatch"), "Display");
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Colour"), Type::Colour, colourData(ON_Color(255, 128, 0)))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Colour"), Type::Colour)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::colour(colourIn(a.in[0])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    const char* R = QT_TRANSLATE_NOOP("DNURBS", "Red");
    const char* G = QT_TRANSLATE_NOOP("DNURBS", "Green");
    const char* B = QT_TRANSLATE_NOOP("DNURBS", "Blue");
    {
        NodeKind k = kind("colour.rgb", QT_TRANSLATE_NOOP("DNURBS", "Colour RGB"), "Display");
        k.inputs = {in("Alpha", Type::Integer, integer(255)), in(R, Type::Integer, integer(255)), in(G, Type::Integer, integer(128)),
                    in(B, Type::Integer, integer(0))};
        k.outputs = {out("Colour", Type::Colour)};
        k.run = [](RunArgs& a, std::string& error) {
            long long v[4];
            for (int i = 0; i < 4; ++i) {
                v[i] = integerOf(a.in[size_t(i)]);
                if (v[i] < 0 || v[i] > 255) {
                    error = tr("Channels are 0 to 255.");
                    return false;
                }
            }
            a.out[0].push_back(Value::colour(make({v[1] / 255.0, v[2] / 255.0, v[3] / 255.0}, v[0] / 255.0)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(maker("colour.rgb_f", QT_TRANSLATE_NOOP("DNURBS", "Colour RGB (0-1)"),
                       {alphaPort(1), in(R, Type::Number, num(1)), in(G, Type::Number, num(0.5)), in(B, Type::Number, num(0))},
                       [](const std::vector<double>& v) { return make({v[1], v[2], v[3]}, v[0]); }));
    const char* H = QT_TRANSLATE_NOOP("DNURBS", "Hue");
    const char* S = QT_TRANSLATE_NOOP("DNURBS", "Saturation");
    const char* L = QT_TRANSLATE_NOOP("DNURBS", "Luminance");
    const char* V = QT_TRANSLATE_NOOP("DNURBS", "Value");
    ks.push_back(maker("colour.hsl", QT_TRANSLATE_NOOP("DNURBS", "Colour HSL"),
                       {alphaPort(1), in(H, Type::Number, num(0.08)), in(S, Type::Number, num(1)), in(L, Type::Number, num(0.5))},
                       [](const std::vector<double>& v) { return make(fromHSL(v[1], v[2], v[3]), v[0]); }));
    ks.push_back(maker("colour.hsv", QT_TRANSLATE_NOOP("DNURBS", "Colour HSV"),
                       {alphaPort(1), in(H, Type::Number, num(0.08)), in(S, Type::Number, num(1)), in(V, Type::Number, num(1))},
                       [](const std::vector<double>& v) { return make(fromHSV(v[1], v[2], v[3]), v[0]); }));
    ks.push_back(maker("colour.cmyk", QT_TRANSLATE_NOOP("DNURBS", "Colour CMYK"),
                       {in(QT_TRANSLATE_NOOP("DNURBS", "Cyan"), Type::Number, num(0)),
                        in(QT_TRANSLATE_NOOP("DNURBS", "Magenta"), Type::Number, num(0.5)),
                        in(QT_TRANSLATE_NOOP("DNURBS", "Yellow"), Type::Number, num(1)),
                        in(QT_TRANSLATE_NOOP("DNURBS", "Black"), Type::Number, num(0))},
                       [](const std::vector<double>& v) { return make(fromCMYK(v[0], v[1], v[2], v[3]), 1); }));
    ks.push_back(maker("colour.xyz", QT_TRANSLATE_NOOP("DNURBS", "Colour XYZ"),
                       {alphaPort(1), in("X", Type::Number, num(0.95)), in("Y", Type::Number, num(1)), in("Z", Type::Number, num(1.09))},
                       [](const std::vector<double>& v) { return make(fromXYZ(v[1], v[2], v[3]), v[0]); }));
    ks.push_back(maker("colour.lab", QT_TRANSLATE_NOOP("DNURBS", "Colour Lab"),
                       {alphaPort(1), in(L, Type::Number, num(65)), in("A", Type::Number, num(40)), in("B", Type::Number, num(70))},
                       [](const std::vector<double>& v) { return make(fromLab(v[1], v[2], v[3]), v[0]); }));
    ks.push_back(maker("colour.lch", QT_TRANSLATE_NOOP("DNURBS", "Colour LCH"),
                       {alphaPort(1), in(L, Type::Number, num(65)), in(QT_TRANSLATE_NOOP("DNURBS", "Chroma"), Type::Number, num(80)),
                        in(H, Type::Number, num(0.17))},
                       [](const std::vector<double>& v) { return make(fromLCH(v[1], v[2], v[3]), v[0]); }));
    ks.push_back(splitter("colour.split_argb", QT_TRANSLATE_NOOP("DNURBS", "Split ARGB"), {"Alpha", R, G, B}, [](const ON_Color& c) {
        const RGB v = rgbOf(c);
        return std::array<double, 4>{alphaOf(c), v[0], v[1], v[2]};
    }));
    ks.push_back(splitter("colour.split_ahsl", QT_TRANSLATE_NOOP("DNURBS", "Split AHSL"), {"Alpha", H, S, L}, [](const ON_Color& c) {
        const auto v = toHSL(rgbOf(c));
        return std::array<double, 4>{alphaOf(c), v[0], v[1], v[2]};
    }));
    ks.push_back(splitter("colour.split_ahsv", QT_TRANSLATE_NOOP("DNURBS", "Split AHSV"), {"Alpha", H, S, V}, [](const ON_Color& c) {
        const auto v = toHSV(rgbOf(c));
        return std::array<double, 4>{alphaOf(c), v[0], v[1], v[2]};
    }));
    {
        NodeKind k = kind("colour.gradient", QT_TRANSLATE_NOOP("DNURBS", "Gradient"), "Display");
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Lower Limit"), Type::Number, num(0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Upper Limit"), Type::Number, num(1)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Parameter"), Type::Number, num(0.5)),
                    maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Colours"), Type::Colour)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Preset"), Type::Integer, integer(0))};
        k.outputs = {out("Colour", Type::Colour)};
        k.run = [](RunArgs& a, std::string& error) {
            const double lo = number(a.in[0]), hi = number(a.in[1]), t = number(a.in[2]);
            if (!finite(lo, error) || !finite(hi, error) || !finite(t, error)) return false;
            std::vector<std::pair<double, ON_Color>> stops;
            const Data& cs = a.in[3];
            if (cs.size() == 1) stops = {{0, colourIn(cs)}, {1, colourIn(cs)}};
            else if (cs.size() > 1)
                for (size_t i = 0; i < cs.size(); ++i) stops.push_back({double(i) / double(cs.size() - 1), colourIn({cs[i]})});
            else {
                const long long p = integerOf(a.in[4]);
                if (p < 0 || p > 4) {
                    error = tr("Preset is 0 to 4: 0 heat, 1 greys, 2 spectrum, 3 sea, 4 dusk.");
                    return false;
                }
                stops = preset(p);
            }
            const double u = hi != lo ? (t - lo) / (hi - lo) : 0;
            a.out[0].push_back(Value::colour(gradientAt(stops, u)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    const std::vector<std::pair<const char*, const char*>> said = {
        {"colour.swatch", QT_TRANSLATE_NOOP("DNURBS", "One colour, typed as #rrggbb, r,g,b or a name")},
        {"colour.rgb", QT_TRANSLATE_NOOP("DNURBS", "A colour from alpha, red, green and blue, 0 to 255 each")},
        {"colour.rgb_f", QT_TRANSLATE_NOOP("DNURBS", "A colour from alpha, red, green and blue, 0 to 1 each")},
        {"colour.hsl", QT_TRANSLATE_NOOP("DNURBS", "A colour from hue, saturation and lightness (0 to 1; hue round the wheel)")},
        {"colour.hsv", QT_TRANSLATE_NOOP("DNURBS", "A colour from hue, saturation and value (0 to 1; hue round the wheel)")},
        {"colour.cmyk", QT_TRANSLATE_NOOP("DNURBS", "A colour from cyan, magenta, yellow and black ink, 0 to 1 each")},
        {"colour.xyz", QT_TRANSLATE_NOOP("DNURBS", "A colour from CIE 1931 X, Y and Z (daylight white, Y 0 to 1)")},
        {"colour.lab", QT_TRANSLATE_NOOP("DNURBS", "A colour from CIE L*a*b*: lightness 0 to 100 and two opponent axes")},
        {"colour.lch", QT_TRANSLATE_NOOP("DNURBS", "A colour from lightness, chroma and hue (the polar form of L*a*b*)")},
        {"colour.split_argb", QT_TRANSLATE_NOOP("DNURBS", "A colour's alpha, red, green and blue, 0 to 1 each")},
        {"colour.split_ahsl", QT_TRANSLATE_NOOP("DNURBS", "A colour's alpha, hue, saturation and lightness, 0 to 1 each")},
        {"colour.split_ahsv", QT_TRANSLATE_NOOP("DNURBS", "A colour's alpha, hue, saturation and value, 0 to 1 each")},
        {"colour.gradient", QT_TRANSLATE_NOOP("DNURBS", "The colour at a parameter between two limits, along your colours or a preset")},
    };
    for (const auto& [key, line] : said) addKindDescription(key, line);
    return ks;
}

const bool added = addKindSource(colourKinds);

}  // namespace

}  // namespace dn::nodes::kindlib

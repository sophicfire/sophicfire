// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41D (docs/commands/diagram.md, section 10): nodes that turn the Environment pack's results into analysis layers
// for the Diagram command. A layer is JSON text that starts with {"sophicfire_diagram_layer":1 (the app's
// core/DiagramAnalysis.h reads it); the pack never includes the app's headers, so it writes the JSON itself.
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "DiagramKinds.h"
#include "sophicfire/NodePlugin.h"

namespace {

constexpr uint32_t L = SF_PORT_WHOLE_LIST;
constexpr uint32_t O = SF_PORT_OPTIONAL;

// ---- JSON writing

void number(std::string& o, double v)
{
    if (!std::isfinite(v) || std::fabs(v) > 1e15) v = 0;
    char b[40];
    std::snprintf(b, sizeof b, "%.4f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0" || s.empty()) s = "0";
    o += s;
}

void text(std::string& o, const std::string& s)
{
    o += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += char(c);
        else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else o += char(c);
    }
    o += '"';
}

struct Writer {
    std::string o = "{\"sophicfire_diagram_layer\":1";
    void key(const char* k)
    {
        o += ",\"";
        o += k;
        o += "\":";
    }
    void str(const char* k, const std::string& v)
    {
        if (v.empty()) return;
        key(k);
        text(o, v);
    }
    void nums(const char* k, const std::vector<double>& v)
    {
        if (v.empty()) return;
        key(k);
        list(v);
    }
    void list(const std::vector<double>& v)
    {
        o += '[';
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) o += ',';
            number(o, v[i]);
        }
        o += ']';
    }
    void lists(const char* k, const std::vector<std::vector<double>>& v)
    {
        if (v.empty()) return;
        key(k);
        o += '[';
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) o += ',';
            list(v[i]);
        }
        o += ']';
    }
    std::string done() { return o + "}"; }
};

// ---- reading inputs

double num(const SfInput* in, uint32_t i, size_t k = 0)
{
    if (k >= in[i].count) return NAN;
    const SfValue& v = in[i].values[k];
    if (v.type == SF_NUMBER) return v.num[0];
    if (v.type == SF_INTEGER || v.type == SF_BOOLEAN) return double(v.integer);
    return NAN;
}

std::string str(const SfInput* in, uint32_t i)
{
    if (!in[i].count || in[i].values[0].type != SF_TEXT || !in[i].values[0].text) return {};
    return in[i].values[0].text;
}

// Points and vectors as a flat xyz list (only finite ones; `keep` marks which were taken).
std::vector<double> triples(const SfInput* in, uint32_t i, std::vector<char>* keep = nullptr)
{
    std::vector<double> f;
    if (keep) keep->assign(in[i].count, 0);
    for (size_t k = 0; k < in[i].count; ++k) {
        const SfValue& v = in[i].values[k];
        if (v.type != SF_POINT && v.type != SF_VECTOR) continue;
        if (!std::isfinite(v.num[0]) || !std::isfinite(v.num[1]) || !std::isfinite(v.num[2])) continue;
        f.insert(f.end(), {v.num[0], v.num[1], v.num[2]});
        if (keep) (*keep)[k] = 1;
    }
    return f;
}

std::vector<double> numbers(const SfInput* in, uint32_t i)
{
    std::vector<double> f;
    for (size_t k = 0; k < in[i].count; ++k) f.push_back(num(in, i, k));
    return f;
}

std::vector<std::vector<double>> polylines(const SfInput* in, uint32_t i)
{
    std::vector<std::vector<double>> out;
    for (size_t k = 0; k < in[i].count; ++k) {
        const SfValue& v = in[i].values[k];
        if (v.type != SF_POLYLINE || !v.points || v.point_count < 2 || v.point_count > 1000000) continue;
        std::vector<double> l(v.points, v.points + 3 * v.point_count);
        bool ok = true;
        for (double x : l) ok = ok && std::isfinite(x);
        if (ok) out.push_back(std::move(l));
    }
    return out;
}

int emit(const SfHost* h, SfRun* run, const std::string& json)
{
    SfValue v{};
    v.type = SF_TEXT;
    v.text = json.c_str();
    h->emit(run, 0, &v);
    return 1;
}

int fail(const SfHost* h, SfRun* run, const char* why)
{
    h->fail(run, why);
    return 0;
}

template <SfComputeFn F>
int guarded(const SfHost* h, SfRun* run, const SfInput* in, uint32_t n)
{
    try {
        return F(h, run, in, n);
    } catch (const std::exception& e) {
        return fail(h, run, e.what());
    } catch (...) {
        return fail(h, run, "The diagram layer could not be made.");
    }
}

// ---- the kinds

const size_t kMaxItems = 2000000;

int sunRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    Writer w;
    w.str("type", "sun");
    w.str("label", str(in, 5));
    const auto sun = triples(in, 1);
    if (!sun.empty()) {
        if (!(sun[2] > -1e12)) return fail(h, run, "Sun must be a vector towards the sun.");
        w.nums("sun", {sun[0], sun[1], sun[2]});
    }
    const auto centre = triples(in, 4);
    if (!centre.empty()) w.nums("centre", {centre[0], centre[1], centre[2]});
    const auto shadows = polylines(in, 0);
    if (shadows.size() > kMaxItems) return fail(h, run, "Too many shadow outlines.");
    w.lists("lines", shadows);
    w.lists("arcs", polylines(in, 2));
    w.nums("points", triples(in, 3));
    if (shadows.empty() && sun.empty()) h->warn(run, "Nothing to draw: give Shadows (Shadow's Outlines) and the Sun vector.");
    return emit(h, run, w.done());
}

int fieldRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    const auto values = numbers(in, 2);
    if (values.size() > kMaxItems) return fail(h, run, "More than 2 million values.");
    const auto th = numbers(in, 5);
    for (size_t k = 0; k < th.size(); ++k)
        if (!std::isfinite(th[k]) || (k && !(th[k] > th[k - 1]))) return fail(h, run, "Thresholds must be numbers that rise.");
    if (th.size() > 8) return fail(h, run, "At most 8 thresholds (9 bands).");
    std::vector<double> pts;
    // A mesh: one value a face, at the face's centre.
    if (in[0].count) {
        const SfValue& m = in[0].values[0];
        if (m.type != SF_MESH || !m.points || !m.faces) return fail(h, run, "Mesh must be a mesh (Sunlight Hours' or Solar Radiation's Mesh input).");
        if (m.face_count != values.size())
            return fail(h, run, "Values must have one value a mesh face (the analysis node's Hours or Values).");
        for (size_t f = 0; f < m.face_count; ++f) {
            const int32_t* q = m.faces + 4 * f;
            double c[3] = {0, 0, 0};
            int n = 0;
            for (int k = 0; k < 4; ++k) {
                if (k == 3 && q[3] == q[2]) break;
                if (q[k] < 0 || size_t(q[k]) >= m.point_count) return fail(h, run, "The mesh has a face with a vertex it does not have.");
                for (int d = 0; d < 3; ++d) c[d] += m.points[3 * size_t(q[k]) + d];
                ++n;
            }
            pts.insert(pts.end(), {c[0] / n, c[1] / n, c[2] / n});
        }
    } else {
        std::vector<char> keep;
        pts = triples(in, 1, &keep);
        if (in[1].count != values.size()) return fail(h, run, "Give Points and Values of the same length (or a Mesh with a value a face).");
        std::vector<double> v2;
        for (size_t k = 0; k < values.size(); ++k)
            if (keep[k]) v2.push_back(values[k]);
        if (pts.empty()) return fail(h, run, "Give a Mesh (one value a face) or Points with their Values.");
        Writer w;
        w.str("type", "field");
        w.str("quantity", str(in, 3));
        w.str("unit", str(in, 4));
        w.nums("points", pts);
        w.nums("values", v2);
        w.nums("thresholds", th);
        return emit(h, run, w.done());
    }
    Writer w;
    w.str("type", "field");
    w.str("quantity", str(in, 3));
    w.str("unit", str(in, 4));
    w.nums("points", pts);
    w.nums("values", values);
    w.nums("thresholds", th);
    return emit(h, run, w.done());
}

int windRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    if (in[0].count > kMaxItems) return fail(h, run, "More than 2 million points.");
    std::vector<char> keep;
    const auto pts = triples(in, 0, &keep);
    const auto speeds = numbers(in, 2), ratios = numbers(in, 3);
    if (speeds.size() != in[0].count) return fail(h, run, "Speeds must have one speed a point (Wind Field's Speeds and Points).");
    if (in[1].count && in[1].count != in[0].count) return fail(h, run, "Vectors must have one vector a point.");
    if (in[3].count && in[3].count != in[0].count) return fail(h, run, "Ratios must have one ratio a point.");
    std::vector<double> s2, r2, v2;
    for (size_t k = 0; k < keep.size(); ++k) {
        if (!keep[k]) continue;
        s2.push_back(speeds[k]);
        if (in[3].count) r2.push_back(ratios[k]);
        if (in[1].count) {
            const SfValue& v = in[1].values[k];
            v2.insert(v2.end(), {v.num[0], v.num[1], v.num[2]});
        }
    }
    // Streamlines with the speed at every vertex (Streamlines' Speeds, split by its Counts).
    const auto lines = polylines(in, 4);
    const auto lineSpeeds = numbers(in, 5);
    std::vector<std::vector<double>> per;
    if (!lineSpeeds.empty()) {
        std::vector<double> counts = numbers(in, 6);
        if (counts.empty())
            for (const auto& l : lines) counts.push_back(double(l.size() / 3));
        size_t at = 0;
        for (double c : counts) {
            if (!(c >= 0) || at + size_t(c) > lineSpeeds.size()) return fail(h, run, "Line Speeds and Counts do not match (Streamlines gives both).");
            per.emplace_back(lineSpeeds.begin() + std::ptrdiff_t(at), lineSpeeds.begin() + std::ptrdiff_t(at + size_t(c)));
            at += size_t(c);
        }
        if (per.size() != lines.size()) return fail(h, run, "Counts must have one count a streamline.");
    }
    const auto th = numbers(in, 7);
    for (size_t k = 0; k < th.size(); ++k)
        if (!std::isfinite(th[k]) || (k && !(th[k] > th[k - 1]))) return fail(h, run, "Thresholds must be numbers that rise.");
    if (th.size() > 8) return fail(h, run, "At most 8 thresholds (9 bands).");
    Writer w;
    w.str("type", "wind");
    w.str("unit", "m/s");
    w.nums("points", pts);
    w.nums("values", s2);
    w.nums("vectors", v2);
    w.nums("ratios", r2);
    w.lists("lines", lines);
    w.lists("line_values", per);
    w.nums("thresholds", th);
    return emit(h, run, w.done());
}

int sightRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    Writer w;
    w.str("type", "sight");
    const auto seen = polylines(in, 0), blocked = polylines(in, 1);
    if (seen.size() + blocked.size() > kMaxItems) return fail(h, run, "Too many sight lines.");
    w.lists("lines", seen);
    w.lists("lines2", blocked);
    if (seen.empty() && blocked.empty()) h->warn(run, "No sight lines: connect Sight Lines' Visible and Blocked.");
    return emit(h, run, w.done());
}

const char* const kIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.5'>"
    "<rect x='3.5' y='3.5' width='17' height='17' rx='1'/><path d='M3.5 16.5h17' stroke-width='1'/>"
    "<path d='M7 12.5l3-3 2.5 2 4-4.5' stroke-linecap='round' stroke-linejoin='round'/></svg>";

const SfPortInfo kDiagramOut[] = {
    {"Diagram", SF_TEXT, 0, nullptr, "An analysis layer for the Diagram command (Diagram Source=Analysis draws every one in the graph)."},
};

const SfPortInfo kSunIn[] = {
    {"Shadows", SF_POLYLINE, L | O, nullptr, "Shadow outlines on the ground (Shadow's Outlines)."},
    {"Sun", SF_VECTOR, O, nullptr, "Vector towards the sun (Sun Position's Vector)."},
    {"Day Arcs", SF_POLYLINE, L | O, nullptr, "The day's path of the sun (Sun Path's Day Arcs)."},
    {"Sun Points", SF_POINT, L | O, nullptr, "The sun at each step (Sun Path's Points): small dots on the arc."},
    {"Centre", SF_POINT, 0, "0,0,0", "Sun Path's Centre (the arcs are read as directions from it)."},
    {"Label", SF_TEXT, O, nullptr, "When, next to the sun (\"6/21 15:00\")."},
};
const SfPortInfo kFieldIn[] = {
    {"Mesh", SF_MESH, O, nullptr, "The analysed mesh: one value a face (Sunlight Hours' or Solar Radiation's Mesh input)."},
    {"Points", SF_POINT, L | O, nullptr, "Or points, one value each."},
    {"Values", SF_NUMBER, L, nullptr, "The values (Hours, Values)."},
    {"Quantity", SF_TEXT, 0, "radiation", "radiation, hours, or any name (the legend's)."},
    {"Unit", SF_TEXT, O, "kWh/m²", "Shown after the legend."},
    {"Thresholds", SF_NUMBER, L | O, nullptr, "Band edges, rising (empty: 4 round numbers over the values' range)."},
};
const SfPortInfo kWindIn[] = {
    {"Points", SF_POINT, L, nullptr, "Wind Field's Points."},
    {"Vectors", SF_VECTOR, L | O, nullptr, "Wind Field's Vectors (the red arrows point along them)."},
    {"Speeds", SF_NUMBER, L, nullptr, "Wind Field's Speeds, m/s (the comfort bands)."},
    {"Ratios", SF_NUMBER, L | O, nullptr, "Wind Field's Ratios: red arrows where the speed-up passes the style's (1.2)."},
    {"Streamlines", SF_POLYLINE, L | O, nullptr, "Streamlines' Streamlines."},
    {"Line Speeds", SF_NUMBER, L | O, nullptr, "Streamlines' Speeds (each vertex)."},
    {"Counts", SF_INTEGER, L | O, nullptr, "Streamlines' Counts."},
    {"Thresholds", SF_NUMBER, L | O, nullptr, "Comfort band edges, m/s, rising (empty: Lawson 4, 6, 8, 10)."},
};
const SfPortInfo kSightIn[] = {
    {"Visible", SF_POLYLINE, L | O, nullptr, "Sight Lines' Visible."},
    {"Blocked", SF_POLYLINE, L | O, nullptr, "Sight Lines' Blocked (the part past the first obstacle is drawn red)."},
};

#define N(a) uint32_t(sizeof(a) / sizeof((a)[0]))
const SfKindInfo kDiagramKinds[] = {
    {sizeof(SfKindInfo), "diagram.sun", "Sun Diagram", "Environment", "Shadows, the sun and its path as a diagram layer.",
     "Drawn by the Diagram command (Source=Analysis): shadows pale grey, a yellow light wedge from the sun icon, the day's path a thin arc.",
     kIcon, kSunIn, N(kSunIn), kDiagramOut, N(kDiagramOut), guarded<sunRun>},
    {sizeof(SfKindInfo), "diagram.field", "Field Diagram", "Environment", "Sunlight hours or radiation as a diagram layer.",
     "Drawn by the Diagram command (Source=Analysis): a single-hue ramp from the style in 4-5 bands with contour lines, no mesh lines.",
     kIcon, kFieldIn, N(kFieldIn), kDiagramOut, N(kDiagramOut), guarded<fieldRun>},
    {sizeof(SfKindInfo), "diagram.wind", "Wind Diagram", "Environment", "A wind field, its streamlines and comfort as a diagram layer.",
     "Drawn by the Diagram command (Source=Analysis): thin blue-grey streamlines whose dashes and weight follow the speed, small red "
     "see-through arrows where it is windy, the comfort bands as a pale ramp.",
     kIcon, kWindIn, N(kWindIn), kDiagramOut, N(kDiagramOut), guarded<windRun>},
    {sizeof(SfKindInfo), "diagram.sight", "Sight Diagram", "Environment", "Sight lines as a diagram layer.",
     "Drawn by the Diagram command (Source=Analysis): thin lines; a blocked one turns to red dashes past the first obstacle.",
     kIcon, kSightIn, N(kSightIn), kDiagramOut, N(kDiagramOut), guarded<sightRun>},
};

}  // namespace

namespace sfenv {
const SfKindInfo* diagramKinds(uint32_t* count)
{
    *count = N(kDiagramKinds);
    return kDiagramKinds;
}
}  // namespace sfenv

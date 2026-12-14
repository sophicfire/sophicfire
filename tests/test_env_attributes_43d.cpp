// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43D (docs/commands/nodes_attributes.md, "分析结果写成属性"): the Environment results as element attributes.
// Sun Hours on Faces and Radiation on Faces give the pack's own numbers on the faces; Wind on Points gives Wind Field's
// speeds and Wind Comfort's bands on points; Code Sunlight on Windows gives the Analysis command's hours (computeSunlight)
// at its sample points, and the same hours at given window points. The pack's own kinds give no attributes (unchanged).
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/AnalysisCode.h"
#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

std::string packFolder()
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_env_attr_43d";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir.string();
}

bool loadEnvironment()
{
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(packFolder(), {});
    return findKind("native:Environment/sun.hours") != nullptr;
}

void doneWithEnvironment()
{
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    loadNodePacks(packFolder(), {});
}

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    explicit Run(const std::string& request)
    {
        // Card 46A: these graphs are drawn in metres, as the Environment pack works: a metre model (their lengths are
        // the model's units since 46A).
        model.setUnits(ON::LengthUnitSystem::Meters);
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    NodeId id(const char* name) const { return findNamedNode(g, name); }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeId n = id(name);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(id(name));
        return s ? s->error : "no state";
    }
    std::string warnings(const char* name) const
    {
        const NodeState* s = g.state(id(name));
        std::string w;
        if (s)
            for (const auto& x : s->warnings) w += x + " | ";
        return w;
    }
};

std::vector<double> numbersOf(const Data& d)
{
    std::vector<double> v;
    for (const Value& x : d)
        if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
    return v;
}

const at::Column* column(const Data& d, const char* name, at::Domain dom)
{
    if (d.empty()) return nullptr;
    const auto* g = d.front().asGeometry();
    if (!g || !*g) return nullptr;
    const at::AttrPtr a = at::attributesOf(*g);
    const at::Column* c = a ? a->find(name) : nullptr;
    return c && c->domain == dom ? c : nullptr;
}

bool sameNumbers(const std::vector<double>& a, const std::vector<double>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::fabs(a[i] - b[i]) > 1e-9 * std::max(1.0, std::fabs(a[i]))) return false;
    return true;
}

const char* kTwoSlabs = R"({"name": "south", "kind": "sf.box_2pt", "set": {"A": "-20,-6,0", "B": "20,6,24"}},
    {"name": "north", "kind": "sf.box_2pt", "set": {"A": "-20,22,0", "B": "20,34,45"}})";

}  // namespace

// Code Sunlight on Windows: the same samples and hours as computeSunlight; pass / fail groups; given windows.
TEST(env_attr_43d_sunlight_code)
{
    Run r(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code"}],
        "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings"]})");
    CHECK(r.ok);
    if (!r.ok) std::printf("    %s\n", r.why.c_str());
    CHECK(r.error("sun").empty());
    if (!r.error("sun").empty()) std::printf("    %s\n", r.error("sun").c_str());
    const Data& win = r.out("sun", "Windows");
    CHECK(win.size() == 1);
    const at::Column* h = column(win, "sun_hours", at::Domain::Point);
    const at::Column* pass = column(win, "pass", at::Domain::Point);
    const at::Column* fail = column(win, "fail", at::Domain::Point);
    const at::Column* floor = column(win, "floor", at::Domain::Point);
    const at::Column* facing = column(win, "facing", at::Domain::Point);
    CHECK(h && pass && fail && floor && facing);
    if (!h || !pass || !fail || !floor || !facing) return;
    // The reference: computeSunlight with the same parameters (大寒, Shanghai, metres; step 2 minutes).
    std::vector<std::shared_ptr<const ON_Geometry>> bs;
    for (const char* n : {"south", "north"}) bs.push_back(*r.out(n, "Box").front().asGeometry());
    dn::SunlightParams p;
    const dn::SunlightStandard* st = dn::sunlightStandard("dahan");
    p.month = st->month, p.day = st->day, p.start = st->start, p.end = st->end;
    p.stepMinutes = 2;
    const dn::SunlightResult ref = dn::computeSunlight(bs, bs, p);
    CHECK(ref.samples.size() == h->size() && !ref.samples.empty());
    std::vector<double> want;
    for (const auto& s : ref.samples) want.push_back(s.hours);
    CHECK(sameNumbers(h->num, want));
    CHECK(sameNumbers(numbersOf(r.out("sun", "Hours")), want));
    size_t passing = 0, failing = 0, mixed = 0;
    for (size_t i = 0; i < h->size(); ++i) {
        passing += pass->flag[i], failing += fail->flag[i];
        mixed += pass->flag[i] == fail->flag[i];
        CHECK(bool(pass->flag[i]) == (h->num[i] >= 2 - 1e-9));
    }
    CHECK(mixed == 0);
    // The north slab's low floors are in the south slab's shadow: some fail, the upper floors pass.
    CHECK(failing > 0 && passing > 0);
    std::printf("    %zu windows, %zu pass, %zu fail\n", h->size(), passing, failing);
    CHECK(!r.out("sun", "Table").empty() && r.out("sun", "Table").front().asText()->find("building\tfloor") == 0);
    // Given windows: the same points and facings give the same hours; without Facing, the nearest facade's normal.
    std::string pts, fac;
    for (size_t i = 0; i < ref.samples.size(); ++i) {
        char b[200];
        std::snprintf(b, sizeof b, "%s[%.17g,%.17g,%.17g]", i ? "," : "", ref.samples[i].p.x, ref.samples[i].p.y, ref.samples[i].p.z);
        pts += b;
        std::snprintf(b, sizeof b, "%s[%.17g,%.17g,%.17g]", i ? "," : "", ref.samples[i].n.x, ref.samples[i].n.y, ref.samples[i].n.z);
        fac += b;
    }
    Run g1(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code", "set": {"Windows": [)" + pts +
           R"(]}}], "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings"]})");
    CHECK(g1.ok && g1.error("sun").empty());
    if (!g1.error("sun").empty()) std::printf("    given: %s %s\n", g1.error("sun").c_str(), g1.why.c_str());
    const at::Column* h1 = column(g1.out("sun", "Windows"), "sun_hours", at::Domain::Point);
    CHECK(h1 && sameNumbers(h1->num, want));
    const at::Column* f1 = column(g1.out("sun", "Windows"), "floor", at::Domain::Point);
    CHECK(f1 && f1->ints == floor->ints);
    // Another day: 冬至 gives other hours.
    Run d(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code", "set": {"Day": "冬至"}}],
        "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings"]})");
    CHECK(d.ok && d.error("sun").empty());
    CHECK(!d.out("sun", "Summary").empty() && d.out("sun", "Summary").front().asText()->find("冬至日 9-15") == 0);
    Run bad(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code", "set": {"Day": "someday"}}],
        "links": ["south.Box -> sun.Buildings"]})");
    CHECK(bad.error("sun").find("dahan") != std::string::npos);
    // Element Code acts on the attributes at once: a wider window where the sun is short.
    Run c(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code"},
        {"name": "code", "kind": "attr.code", "set": {"Domain": "point", "Code": "@w = 1.5\nif @fail { @w = 2.4 }"}}],
        "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings", "sun.Windows -> code.Geometry"]})");
    const at::Column* w = column(c.out("code", "Geometry"), "w", at::Domain::Point);
    CHECK(w && w->size() == h->size());
    if (w)
        for (size_t i = 0; i < w->size(); ++i) CHECK(w->num[i] == (fail->flag[i] ? 2.4 : 1.5));
}

// The pack's kinds: the same numbers as the pack, written on the faces / points; the pack's own outputs unchanged.
TEST(env_attr_43d_pack_kinds)
{
    if (!loadEnvironment()) {
        std::printf("    Environment pack not loaded from %s\n", DNURBS_ENV_PACK_DIR);
        CHECK(false);
        return;
    }
    // Sun hours: the same hours as Sunlight Hours, and a face group made upstream comes along.
    Run s(R"({"nodes": [
        {"name": "path", "kind": "native:Environment/sun.path", "set": {"Latitude": 31.2, "Longitude": 121.5, "Time Zone": 8, "Start Month": 12, "Start Day": 21, "End Month": 12, "End Day": 21}},
        {"name": "block", "kind": "mesh.box", "set": {"X": 10, "Y": 10, "Z": 20, "X Count": 2, "Y Count": 2, "Z Count": 4}},
        {"name": "other", "kind": "sf.box_2pt", "set": {"A": "-5,-30,0", "B": "5,-15,25"}},
        {"name": "roof", "kind": "attr.code", "set": {"Domain": "face", "Code": "@roof:group = nz > 0.7"}},
        {"name": "native", "kind": "native:Environment/sun.hours"},
        {"name": "hours", "kind": "env.sun_hours_faces"},
        {"name": "short", "kind": "attr.code", "set": {"Domain": "face", "Code": "@short:group = @sun_hours < 2"}}],
        "links": ["block.Mesh -> roof.Geometry", "roof.Geometry -> hours.Mesh", "block.Mesh -> native.Mesh", "path.Vectors -> native.Sun",
                  "path.Vectors -> hours.Sun", "other.Box -> native.Context", "other.Box -> hours.Context", "hours.Mesh -> short.Geometry"]})");
    CHECK(s.ok && s.error("hours").empty() && s.error("native").empty());
    if (!s.error("hours").empty()) std::printf("    hours: %s\n", s.error("hours").c_str());
    const std::vector<double> native = numbersOf(s.out("native", "Hours"));
    const at::Column* sh = column(s.out("hours", "Mesh"), "sun_hours", at::Domain::Face);
    CHECK(sh && !native.empty() && sameNumbers(sh->num, native));
    CHECK(sameNumbers(numbersOf(s.out("hours", "Hours")), native));
    const at::Column* roof = column(s.out("hours", "Mesh"), "roof", at::Domain::Face);
    CHECK(roof && roof->isGroup() && roof->size() == native.size());
    double lo = 1e9, hi = -1;
    for (double v : native) lo = std::min(lo, v), hi = std::max(hi, v);
    CHECK(hi > lo);  // shaded and sunny faces
    const at::Column* shortG = column(s.out("short", "Geometry"), "short", at::Domain::Face);
    CHECK(shortG && shortG->isGroup());
    // The pack's own kind is as it was: no attributes on its mesh.
    const auto* nm = s.out("native", "Mesh").empty() ? nullptr : s.out("native", "Mesh").front().asGeometry();
    CHECK(nm && *nm && !at::attributesOf(*nm));
    CHECK(s.warnings("hours").empty());

    // Radiation: the same values as Solar Radiation with the same weather; and a clear sky without any.
    std::string dni = "\"", dhi = "\"";
    for (int h = 0; h < 8760; ++h) {
        const int t = h % 24;
        const double up = t >= 7 && t <= 17 ? std::sin((t - 6) * 3.14159265 / 12) : 0;
        dni += (h ? ";" : "") + std::to_string(int(700 * up));
        dhi += (h ? ";" : "") + std::to_string(int(120 * up));
    }
    dni += "\"", dhi += "\"";
    Run rd(R"({"nodes": [
        {"name": "tower", "kind": "mesh.box", "set": {"X": 12, "Y": 12, "Z": 30, "X Count": 3, "Y Count": 3, "Z Count": 6}},
        {"name": "dni", "kind": "number", "set": {"Value": )" + dni + R"(}},
        {"name": "dhi", "kind": "number", "set": {"Value": )" + dhi + R"(}},
        {"name": "native", "kind": "native:Environment/solar.radiation", "set": {"Latitude": 31.2, "Longitude": 121.5, "Time Zone": 8, "Sky Density": 1}},
        {"name": "rad", "kind": "env.radiation_faces", "set": {"Latitude": 31.2, "Longitude": 121.5, "Time Zone": 8, "Sky Density": 1}},
        {"name": "clear", "kind": "env.radiation_faces", "set": {"Latitude": 31.2, "Longitude": 121.5, "Time Zone": 8, "Sky Density": 1, "Name": "rad_clear"}}],
        "links": ["tower.Mesh -> native.Mesh", "tower.Mesh -> rad.Mesh", "tower.Mesh -> clear.Mesh", "dni.Value -> native.Direct Normal",
                  "dhi.Value -> native.Diffuse Horizontal", "dni.Value -> rad.Direct Normal", "dhi.Value -> rad.Diffuse Horizontal"]})");
    CHECK(rd.ok && rd.error("rad").empty() && rd.error("native").empty() && rd.error("clear").empty());
    if (!rd.ok || !rd.error("rad").empty()) std::printf("    radiation: %s %s\n", rd.why.c_str(), rd.error("rad").c_str());
    const std::vector<double> nv = numbersOf(rd.out("native", "Values"));
    const at::Column* rc = column(rd.out("rad", "Mesh"), "radiation", at::Domain::Face);
    CHECK(rc && !nv.empty() && sameNumbers(rc->num, nv));
    CHECK(sameNumbers(numbersOf(rd.out("rad", "Total")), numbersOf(rd.out("native", "Total"))));
    const at::Column* cc = column(rd.out("clear", "Mesh"), "rad_clear", at::Domain::Face);
    double top = 0;
    if (cc)
        for (double v : cc->num) top = std::max(top, v);
    CHECK(cc && top > 100);  // a roof in Shanghai gets well over 100 kWh/m2 a year from the clear sky
    std::printf("    radiation: %zu faces, clear-sky roof %.0f kWh/m2\n", nv.size(), top);

    // Wind: the points and speeds of Wind Field, the bands of Wind Comfort.
    Run w(R"({"nodes": [
        {"name": "a", "kind": "sf.box_2pt", "set": {"A": "-15,-5,0", "B": "-2,5,20"}},
        {"name": "b", "kind": "sf.box_2pt", "set": {"A": "2,-5,0", "B": "15,5,20"}},
        {"name": "field", "kind": "native:Environment/wind.field", "set": {"Direction": 0, "Speed": 6, "Quality": 1, "Cell Size": 2}},
        {"name": "comfort", "kind": "native:Environment/wind.comfort"},
        {"name": "wind", "kind": "env.wind_points", "set": {"Direction": 0, "Speed": 6, "Quality": 1, "Cell Size": 2}},
        {"name": "screen", "kind": "attr.code", "set": {"Domain": "point", "Code": "@screen:group = @wind_speed > A", "A": 5}}],
        "links": ["a.Box -> field.Buildings", "b.Box -> field.Buildings", "a.Box -> wind.Buildings", "b.Box -> wind.Buildings",
                  "field.Speeds -> comfort.Speeds", "field.Points -> comfort.Points", "wind.Points -> screen.Geometry"]})");
    CHECK(w.ok && w.error("wind").empty() && w.error("field").empty());
    if (!w.error("wind").empty()) std::printf("    wind: %s\n", w.error("wind").c_str());
    const std::vector<double> speeds = numbersOf(w.out("field", "Speeds"));
    const at::Column* ws = column(w.out("wind", "Points"), "wind_speed", at::Domain::Point);
    CHECK(ws && !speeds.empty() && sameNumbers(ws->num, speeds));
    const at::Column* band = column(w.out("wind", "Points"), "comfort", at::Domain::Point);
    const std::vector<double> bands = numbersOf(w.out("comfort", "Bands"));
    std::vector<double> got;
    if (band)
        for (long long b : band->ints) got.push_back(double(b));
    CHECK(band && sameNumbers(got, bands));
    CHECK(column(w.out("wind", "Points"), "wind", at::Domain::Point) && column(w.out("wind", "Points"), "unsafe", at::Domain::Point) &&
          column(w.out("wind", "Points"), "wind_ratio", at::Domain::Point));
    const at::Column* scr = column(w.out("screen", "Geometry"), "screen", at::Domain::Point);
    size_t strong = 0;
    if (scr)
        for (unsigned char f : scr->flag) strong += f;
    CHECK(scr && strong > 0 && strong < scr->size());
    std::printf("    wind: %zu points, %zu over 5 m/s\n", speeds.size(), strong);
    doneWithEnvironment();

    // Without the pack: a clear error.
    Run none(R"({"nodes": [{"name": "block", "kind": "mesh.box"}, {"name": "hours", "kind": "env.sun_hours_faces", "set": {"Sun": "0,0,1"}}],
        "links": ["block.Mesh -> hours.Mesh"]})");
    CHECK(none.error("hours").find("pack") != std::string::npos);
}

// Found by the 43D scoring: Get Attribute Name=P gives the points' positions when no attribute is called P.
TEST(env_attr_43d_get_positions)
{
    Run r(std::string(R"({"nodes": [)") + kTwoSlabs + R"(, {"name": "sun", "kind": "env.sunlight_code"},
        {"name": "pos", "kind": "attr.get", "set": {"Name": "P"}}],
        "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings", "sun.Windows -> pos.Geometry"]})");
    const Data& p = r.out("pos", "Values");
    const at::Column* h = column(r.out("sun", "Windows"), "sun_hours", at::Domain::Point);
    CHECK(h && p.size() == h->size() && !p.empty() && p.front().asPoint());
    CHECK(r.error("pos").empty());
}

// Found by the 43D scoring: Element Code moving a mesh's points left the copy's cached bounding box (MCP's extents and
// op=data's bbox said the mesh had not moved).
TEST(env_attr_43d_moved_mesh_box)
{
    Run r(R"j({"nodes": [{"name": "pl", "kind": "mesh.plane", "set": {"Width": 20, "Height": 20, "Width Count": 20, "Height Count": 20}},
        {"name": "wave", "kind": "attr.code", "set": {"Domain": "point", "Code": "@P = P + vec(0, 0, 2 * sin(P.x / 3) * cos(P.y / 3))"}}],
        "links": ["pl.Mesh -> wave.Geometry"]})j");
    const Data& d = r.out("wave", "Geometry");
    CHECK(d.size() == 1);
    if (d.empty()) return;
    const ON_BoundingBox b = (*d.front().asGeometry())->BoundingBox();
    CHECK(b.IsValid() && b.m_max.z - b.m_min.z > 3.5);
}

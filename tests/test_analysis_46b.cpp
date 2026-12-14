// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46B (docs/commands/diagram.md 12.7, wind.md, procedural_architecture.md "46B"): analyses on terrain, party walls in
// the code sunlight, canopies in the wind, per-face sun hours on polysurfaces.
//  - analysis_46b_terrain_grid: the sun hours grid lies on a sloping terrain (its points at the ground's height), the
//    drawing gets the ground and its contours, the wind's points stand 1.5 m over it; the same in a millimetre model gives
//    the same hours (and 1000 times the coordinates).
//  - analysis_46b_party_walls: two blocks side by side: no window points on the walls they share, counted in the result
//    and the table; a blank wall (the mass's face attribute window = none) none either; millimetres the same.
//  - analysis_46b_canopy_wind: a slice that follows the ground: a canopy on posts and an open membrane let the wind
//    through below them (a wall of the same plan does not); on a slope the slice is open (the old flat slice was buried).
//  - analysis_46b_brep_faces: Sun Hours / Radiation on Faces take a polysurface: the values come back on its own faces;
//    Element Code picks larger windows where the hours are short and Building Rules follows.
//  - analysis_46b_drape_sheets: Drape on Terrain lays an open surface (an OSM road area) on the ground point by point.
//  - analysis_46b_wind_arrow: the wind's source arrow stays inside its tile.
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <tuple>

#include "core/AnalysisCode.h"
#include "core/AnalysisSetup.h"
#include "core/Document.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn;
using P = ON_3dPoint;
namespace at = dn::nodes::attr;
#define CHECK_NEAR(a, b, tol) CHECK(std::abs(double(a) - double(b)) <= (tol))

namespace {

std::shared_ptr<const ON_Geometry> box46b(double x0, double y0, double x1, double y1, double z1, double z0 = 0, double s = 1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    for (auto& p : c) p = P(p.x * s, p.y * s, p.z * s);
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

bool loadPack46b()
{
    namespace fs = std::filesystem;
    static bool done = false, loaded = false;
    if (done) return loaded;
    done = true;
    const fs::path user = fs::temp_directory_path() / ("sf46b_" + std::to_string(::getpid()));
    fs::create_directories(user);
    nodes::setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    nodes::loadNodePacks(user.string(), {});
    loaded = nodes::findKind("native:Environment/wind.field") != nullptr;
    return loaded;
}

// A slope 160 x 140 m rising north 12% (about 17 m), as a 45D terrain mesh, scaled by s (1000: millimetres).
std::shared_ptr<const ON_Geometry> slope46b(double s = 1)
{
    auto t = tfield::plane(-80, -70, 160, 140, 2, 10, 0.12, 0);
    ON_Mesh m = terrainMesh(*t);
    m.Transform(ON_Xform::DiagonalTransformation(s));
    return std::make_shared<ON_Mesh>(m);
}
double slopeZ(double x, double y) { return 10 + 0.12 * y; }

// Runs a kind straight (as the core's runPack): inputs by name, the rest their defaults.
struct KindRun {
    std::vector<nodes::Data> out;
    std::string error;
    std::vector<std::string> warnings;
};
KindRun runKind(const std::string& key, const std::map<std::string, nodes::Data>& given)
{
    using namespace dn::nodes;
    KindRun r;
    const NodeKind* k = findKind(key);
    if (!k || !k->run) {
        r.error = "no kind " + key;
        return r;
    }
    Node node;
    node.id = 1;
    node.kind = key;
    std::vector<Data> in(k->inputs.size());
    for (size_t i = 0; i < k->inputs.size(); ++i) {
        const auto it = given.find(k->inputs[i].name);
        if (it != given.end()) in[i] = it->second;
        else in[i] = k->inputs[i].defaults;
    }
    r.out.assign(k->outputs.size(), Data{});
    EvalContext ctx;
    Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    ctx.model = &model;
    RunArgs a{node, in, r.out, r.warnings, ctx};
    if (!k->run(a, r.error) && r.error.empty()) r.error = "failed";
    return r;
}

nodes::Data geoms(std::initializer_list<std::shared_ptr<const ON_Geometry>> gs)
{
    nodes::Data d;
    for (const auto& g : gs) d.push_back(nodes::Value::geometry(g));
    return d;
}

}  // namespace

TEST(analysis_46b_terrain_grid)
{
    CHECK(loadPack46b());
    struct Out {
        std::vector<P> pts;
        std::vector<double> vals, windZ;
        size_t contours = 0;
        bool ground = false;
    };
    auto run = [&](double s) {
        Out o;
        AnalysisSetup st;
        st.metersPerUnit = 1 / s;
        // Two houses on the slope, each sitting at the ground's lowest point under it.
        st.buildings = {box46b(-20, -10, -8, 0, slopeZ(0, 0) + 9, slopeZ(0, -10), s), box46b(10, 20, 22, 30, slopeZ(0, 30) + 9, slopeZ(0, 20), s)};
        st.terrain = slope46b(s);
        st.sun = st.sight = false;
        st.field = st.wind = true;
        st.quality = 1;
        st.month = 12, st.day = 21;
        nodes::Graph g;
        const AnalysisGraph ag = buildAnalysisGraph(st, g);
        CHECK(ag.ok);
        if (!ag.ok) {
            std::printf("  %s\n", ag.error.c_str());
            return o;
        }
        std::string why;
        CHECK(runAnalysisGraph(g, ag, nullptr, {}, &why));
        if (!why.empty()) std::printf("  why: %s\n", why.c_str());
        const AnalysisRequest rq = analysisRequestFor(st, g, ag, {});
        for (const auto& sh : rq.sheets)
            for (const auto& l : sh.layers) {
                if (l.type == "field") o.pts = l.points, o.vals = l.values;
                if (l.type == "wind")
                    for (const auto& p : l.points) o.windZ.push_back(p.z - slopeZ(p.x / s, p.y / s) * s);
            }
        o.ground = bool(rq.groundAt);
        o.contours = rq.groundLines.size();
        if (rq.groundAt) CHECK_NEAR(rq.groundAt(0, 30 * s), slopeZ(0, 30) * s, 0.05 * s);
        return o;
    };
    const Out m = run(1), mm = run(1000);
    CHECK(!m.pts.empty() && m.pts.size() == mm.pts.size() && m.ground && m.contours >= 10);
    // The grid's face middles on the slope: 8 m of rise across the site, each 0.25 m over the ground.
    double zlo = 1e9, zhi = -1e9, worst = 0;
    for (const auto& p : m.pts) {
        zlo = std::min(zlo, p.z), zhi = std::max(zhi, p.z);
        worst = std::max(worst, std::fabs(p.z - slopeZ(p.x, p.y) - 0.25));
    }
    std::printf("analysis_46b_terrain_grid: %zu grid faces from z %.1f to %.1f m, off the ground at most %.3f m; %zu contours\n", m.pts.size(), zlo, zhi,
                worst + 0.25, m.contours);
    CHECK(zhi - zlo > 7);
    CHECK(worst < 0.1);
    // Hours: sunny on the open slope, short in the houses' shadows; the same in millimetres.
    double hi = 0, lo = 1e9, diff = 0;
    for (size_t i = 0; i < m.vals.size(); ++i) {
        hi = std::max(hi, m.vals[i]), lo = std::min(lo, m.vals[i]);
        if (i < mm.vals.size()) diff = std::max(diff, std::fabs(m.vals[i] - mm.vals[i]));
    }
    std::printf("  hours %.2f to %.2f; mm vs m differ by at most %.3g h\n", lo, hi, diff);
    CHECK(hi > 6 && lo < hi - 2);
    CHECK(diff < 1e-6);
    for (size_t i = 0; i < m.pts.size() && i < mm.pts.size(); i += 97) CHECK_NEAR(mm.pts[i].z, 1000 * m.pts[i].z, 1e-3);
    // The wind's points 1.5 m over the ground everywhere.
    double wworst = 0;
    for (double dz : m.windZ) wworst = std::max(wworst, std::fabs(dz - 1.5));
    CHECK(!m.windZ.empty() && wworst < 0.1);
}

TEST(analysis_46b_party_walls)
{
    auto run = [&](double s, bool skip, const at::Attributes* attrs, int& south) {
        // A: 0..20, B: 20..40 (sharing x = 20), both 0..12 deep, 18 m high; B's south wall may be blank.
        std::vector<std::shared_ptr<const ON_Geometry>> b = {box46b(0, 0, 20, 12, 18, 0, s), box46b(20, 0, 40, 12, 18, 0, s)};
        SunlightParams p;
        p.metersPerUnit = 1 / s;
        p.skipParty = skip;
        p.stepMinutes = 5;
        p.blank.resize(2);
        if (attrs) p.blank[1] = sunlightBlankFaces(*b[1], attrs);
        const SunlightResult r = computeSunlight(b, b, p);
        int onShared = 0;
        south = 0;
        for (const auto& sm : r.samples) {
            onShared += std::fabs(sm.p.x - 20 * s) < 1e-6 * s && std::fabs(sm.n.x) > 0.9;
            south += sm.building == 1 && sm.n.y < -0.9;
        }
        std::printf("  s %g skip %d: %zu points, %d on the shared wall, party facades %d, blank %d, B south %d; %s", s, int(skip), r.samples.size(), onShared,
                    r.partyFacades, r.blankFacades, south, sunlightTable(r).find("# skipped") != std::string::npos ? "table says so\n" : "\n");
        return std::make_tuple(r, onShared);
    };
    int south = 0;
    std::printf("analysis_46b_party_walls:\n");
    const auto [old, oldShared] = run(1, false, nullptr, south);
    CHECK(oldShared > 0 && old.partyFacades == 0);
    const auto [r, shared] = run(1, true, nullptr, south);
    CHECK(shared == 0);
    CHECK(r.partyFacades == 2);  // A's east wall, B's west wall
    CHECK(sunlightTable(r).find("2 facades against another building") != std::string::npos);
    CHECK(south > 0);
    // B's south face marked blank (window = none on that face of the mass).
    const auto bb = box46b(20, 0, 40, 12, 18);
    const auto* brep = ON_Brep::Cast(bb.get());
    auto col = at::makeColumn("window", at::Domain::Face, at::AType::Text, size_t(brep->m_F.Count()));
    for (int f = 0; f < brep->m_F.Count(); ++f) {
        ON_3dVector n = brep->m_F[f].NormalAt(brep->m_F[f].Domain(0).Mid(), brep->m_F[f].Domain(1).Mid());
        if (brep->m_F[f].m_bRev) n = -n;
        col->txt[size_t(f)] = n.y < -0.9 ? "none" : "";
    }
    at::Attributes attrs;
    attrs.columns.push_back(col);
    const auto [rb, sb] = run(1, true, &attrs, south);
    CHECK(south == 0 && rb.blankFacades == 1 && rb.partyFacades == 2);
    // Millimetres: the same counts and hours.
    const auto [rmm, smm] = run(1000, true, nullptr, south);
    CHECK(rmm.samples.size() == r.samples.size() && rmm.partyFacades == 2 && smm == 0);
    double d = 0;
    for (size_t i = 0; i < r.samples.size() && i < rmm.samples.size(); ++i) d = std::max(d, std::fabs(r.samples[i].hours - rmm.samples[i].hours));
    CHECK(d < 1e-9);
}

TEST(analysis_46b_canopy_wind)
{
    using namespace dn::nodes;
    CHECK(loadPack46b());
    // Wind from the south (blowing north). Probes: open ground upwind, under the canopy's middle, and 6 m behind it.
    const Data probes = {Value::point(P(15, -25, 1.5)), Value::point(P(15, 15, 1.5)), Value::point(P(15, 36, 1.5))};
    auto speeds = [&](const Data& buildings, const Data& terrain, bool follow) {
        std::map<std::string, Data> in = {{"Buildings", buildings}, {"Direction", {Value::number(180)}}, {"Speed", {Value::number(5)}},
                                          {"Quality", {Value::integer(1)}}, {"Points", probes}, {"Follow Ground", {Value::boolean(follow)}}};
        if (!terrain.empty()) in["Terrain"] = terrain;
        const KindRun r = runKind("native:Environment/wind.field", in);
        std::vector<double> v;
        if (!r.error.empty()) std::printf("  wind: %s\n", r.error.c_str());
        for (const Value& x : r.out.size() > 2 ? r.out[2] : Data{}) v.push_back(x.asNumber() ? *x.asNumber() : -1);
        return v;
    };
    // A canopy: a 30 x 30 m slab 0.3 m thick at 4 m on four posts; a block beside it to keep the domain the same size.
    const Data canopy = geoms({box46b(0, 0, 30, 30, 4.3, 4), box46b(0, 0, 0.4, 0.4, 4), box46b(29.6, 0, 30, 0.4, 4), box46b(0, 29.6, 0.4, 30, 4),
                               box46b(29.6, 29.6, 30, 30, 4), box46b(60, 0, 70, 10, 4.3)});
    // A wall across the same width, as high.
    const Data wall = geoms({box46b(0, 14, 30, 16, 4.3), box46b(60, 0, 70, 10, 4.3)});
    // An open membrane: a saddle, two corners down at 0.5 m, two up at 7 m (as a tensile membrane's anchors and masts).
    auto sheet = std::make_shared<ON_Mesh>(100, 121, false, false);
    for (int j = 0; j <= 10; ++j)
        for (int i = 0; i <= 10; ++i) {
            const double u = i / 10.0, v = j / 10.0;
            sheet->SetVertex(j * 11 + i, P(30 * u, 30 * v, 0.5 + 6.5 * (u + v - 2 * u * v)));
        }
    for (int j = 0; j < 10; ++j)
        for (int i = 0; i < 10; ++i) sheet->SetQuad(j * 10 + i, j * 11 + i, j * 11 + i + 1, (j + 1) * 11 + i + 1, (j + 1) * 11 + i);
    const Data membrane = geoms({sheet, box46b(60, 0, 70, 10, 4.3)});
    const auto c1 = speeds(canopy, {}, true), w1 = speeds(wall, {}, true), m0 = speeds(membrane, {}, false), m1 = speeds(membrane, {}, true);
    CHECK(c1.size() == 3 && w1.size() == 3 && m0.size() == 3 && m1.size() == 3);
    if (c1.size() != 3 || w1.size() != 3 || m0.size() != 3 || m1.size() != 3) return;
    std::printf("analysis_46b_canopy_wind: open / under / behind m/s: canopy %.2f %.2f %.2f; wall %.2f %.2f %.2f; membrane old %.2f %.2f %.2f, follow %.2f %.2f %.2f\n",
                c1[0], c1[1], c1[2], w1[0], w1[1], w1[2], m0[0], m0[1], m0[2], m1[0], m1[1], m1[2]);
    // Under the canopy the wind blows near the open speed; behind the wall it is calm.
    CHECK(c1[1] > 0.6 * c1[0]);
    CHECK(w1[2] < 0.5 * w1[0]);
    CHECK(c1[2] > 2 * w1[2]);
    CHECK(m1[1] > 0.6 * m1[0]);
    // On a slope: the old flat slice sits at the lowest point, the hill above it solid; the following one stays open.
    const auto slope = slope46b(1);
    const Data hill = {Value::geometry(slope)};
    const Data onSlope = {Value::point(P(15, -25, slopeZ(15, -25) + 1.5)), Value::point(P(15, 15, slopeZ(15, 15) + 1.5)), Value::point(P(60, 50, slopeZ(60, 50) + 1.5))};
    auto run2 = [&](bool follow) {
        const KindRun r = runKind("native:Environment/wind.field", {{"Buildings", geoms({box46b(0, 0, 30, 10, 20, 0)})}, {"Terrain", hill}, {"Direction", {Value::number(180)}},
                                                                    {"Quality", {Value::integer(1)}}, {"Points", onSlope}, {"Follow Ground", {Value::boolean(follow)}}});
        std::vector<double> v;
        for (const Value& x : r.out.size() > 2 ? r.out[2] : Data{}) v.push_back(x.asNumber() ? *x.asNumber() : -1);
        return v;
    };
    const auto s0 = run2(false), s1 = run2(true);
    CHECK(s0.size() == 3 && s1.size() == 3);
    if (s0.size() == 3 && s1.size() == 3) {
        std::printf("  slope: flat slice %.2f %.2f %.2f, following %.2f %.2f %.2f\n", s0[0], s0[1], s0[2], s1[0], s1[1], s1[2]);
        CHECK(s1[2] > 1 && s0[2] < 0.5);  // up the hill: blowing, against buried
    }
}

TEST(analysis_46b_brep_faces)
{
    using namespace dn::nodes;
    CHECK(loadPack46b());
    // A 12 x 12 x 24 m block with a long 20 m high slab 14 m to its south: the south face's low part is in its shade.
    const auto tower = box46b(0, 0, 12, 12, 24);
    const auto slab = box46b(-20, -26, 32, -14, 20);
    const KindRun path = runKind("native:Environment/sun.path", {{"Latitude", {Value::number(31.2)}}, {"Longitude", {Value::number(121.5)}},
                                                                 {"Time Zone", {Value::number(8)}}, {"Start Month", {Value::integer(1)}},
                                                                 {"Start Day", {Value::integer(20)}}, {"End Month", {Value::integer(1)}},
                                                                 {"End Day", {Value::integer(20)}}, {"Hour Step", {Value::number(0.25)}}});
    const int vi = findKind("native:Environment/sun.path") ? findKind("native:Environment/sun.path")->outputIndex("Vectors") : -1;
    CHECK(vi >= 0);
    if (vi < 0) return;
    const KindRun h = runKind("env.sun_hours_faces", {{"Mesh", {Value::geometry(tower)}}, {"Context", geoms({slab})}, {"Sun", path.out[size_t(vi)]},
                                                      {"Hours Per Vector", {Value::number(0.25)}}, {"Offset", {Value::number(0.05)}}});
    CHECK(h.error.empty());
    if (!h.error.empty()) std::printf("  %s\n", h.error.c_str());
    const auto* gp = h.out.empty() || h.out[0].empty() ? nullptr : h.out[0].front().asGeometry();
    const ON_Brep* b = gp && *gp ? ON_Brep::Cast(gp->get()) : nullptr;
    CHECK(b && b->m_F.Count() == 6);
    if (!b) return;
    const at::AttrPtr a = at::attributesOf(*gp);
    const at::Column* c = a ? a->find("sun_hours") : nullptr;
    CHECK(c && c->domain == at::Domain::Face && c->size() == 6 && h.out[1].size() == 6);
    if (!c || c->size() != 6) return;
    double south = -1, north = -1, east = -1, roof = -1;
    for (int f = 0; f < 6; ++f) {
        ON_3dVector n = b->m_F[f].NormalAt(b->m_F[f].Domain(0).Mid(), b->m_F[f].Domain(1).Mid());
        if (b->m_F[f].m_bRev) n = -n;
        if (n.y < -0.9) south = c->num[size_t(f)];
        if (n.y > 0.9) north = c->num[size_t(f)];
        if (n.x > 0.9) east = c->num[size_t(f)];
        if (n.z > 0.9) roof = c->num[size_t(f)];
    }
    std::printf("analysis_46b_brep_faces: sun hours on the brep's faces: roof %.2f, south %.2f, east %.2f, north %.2f\n", roof, south, east, north);
    CHECK(north < 0.01 && roof > south && south > 0.5 && east > 0);
    // Radiation the same way.
    const KindRun r = runKind("env.radiation_faces", {{"Mesh", {Value::geometry(tower)}}, {"Latitude", {Value::number(31.2)}}, {"Longitude", {Value::number(121.5)}},
                                                      {"Time Zone", {Value::number(8)}}, {"Sky Density", {Value::integer(1)}}});
    CHECK(r.error.empty());
    const auto* rg = r.out.empty() || r.out[0].empty() ? nullptr : r.out[0].front().asGeometry();
    const at::AttrPtr ra = rg ? at::attributesOf(*rg) : nullptr;
    const at::Column* rc = ra ? ra->find("radiation") : nullptr;
    CHECK(rg && ON_Brep::Cast(rg->get()) && rc && rc->size() == 6 && r.out[1].size() == 6);
}

TEST(analysis_46b_drape_sheets)
{
    using namespace dn::nodes;
    // A 40 x 8 m road area (a planar surface, as Import OSM gives it) laid on the slope; a block sits.
    ON_Polyline outline;
    for (const P& p : {P(-20, -4, 0), P(20, -4, 0), P(20, 4, 0), P(-20, 4, 0), P(-20, -4, 0)}) outline.Append(p);
    const ON_PolylineCurve pl(outline);
    ON_Brep* road = ON_BrepTrimmedPlane(ON_Plane::World_xy, pl);
    CHECK(road);
    if (!road) return;
    std::shared_ptr<const ON_Geometry> roadG(road);
    const KindRun d = runKind("terrain.drape", {{"Terrain", {Value::geometry(slope46b(1))}}, {"Geometry", geoms({roadG, box46b(-5, 20, 5, 30, 6)})}});
    CHECK(d.error.empty());
    CHECK(d.out.size() >= 1 && d.out[0].size() == 2);
    if (d.out.empty() || d.out[0].size() != 2) return;
    const auto* m = ON_Mesh::Cast(d.out[0][0].asGeometry()->get());
    CHECK(m && m->VertexCount() > 20);
    double worst = 0;
    if (m)
        for (int i = 0; i < m->VertexCount(); ++i) {
            const ON_3dPoint p = m->Vertex(i);
            worst = std::max(worst, std::fabs(p.z - slopeZ(p.x, p.y)));
        }
    std::printf("analysis_46b_drape_sheets: the road area as %d points on the ground, off it at most %.4f m\n", m ? m->VertexCount() : 0, worst);
    CHECK(worst < 0.01);
    const auto* blk = ON_Brep::Cast(d.out[0][1].asGeometry()->get());
    CHECK(blk && std::fabs(blk->BoundingBox().m_min.z - slopeZ(0, 20)) < 0.3);
}

TEST(analysis_46b_wind_arrow)
{
    // A wind layer from the south-east on a 100 x 60 site, drawn: the source arrow inside the tile's drawing area.
    for (double dir : {135.0, 315.0, 0.0, 90.0}) {
        AnalysisLayer l;
        l.type = "wind";
        const double a = dir * ON_PI / 180;
        const ON_3dVector v(-std::sin(a) * 4, -std::cos(a) * 4, 0);
        for (double y = -28; y <= 28; y += 4)
            for (double x = -48; x <= 48; x += 4) l.points.push_back(P(x, y, 1.5)), l.vectors.push_back(v), l.values.push_back(4), l.ratios.push_back(1);
        AnalysisRequest rq;
        rq.masses = {DiagramObject{box46b(-10, -5, 10, 5, 12), {}, {}, {}, 0}};
        rq.site = ON_BoundingBox(P(-50, -30, 0), P(50, 30, 0));
        AnalysisSheet s;
        s.kind = "wind";
        s.view = DiagramViewKind::Plan;
        s.layers = {l};
        rq.sheets = {s};
        const DiagramSheet sh = buildAnalysisDiagram(rq);
        CHECK(sh.tiles.size() == 1);
        if (sh.tiles.empty()) continue;
        const DiagramTile& t = sh.tiles[0];
        int arrows = 0;
        bool inside = true;
        for (const auto& it : t.items)
            if (it.role == "arrow") {
                ++arrows;
                for (const auto& r : it.rings)
                    for (const auto& p : r) inside = inside && p.x >= t.x && p.x <= t.x + t.w && p.y >= t.y && p.y <= t.drawingBottom;
            }
        CHECK(arrows == 1 && inside);
    }
}

TEST(analysis_46b_windows_example)
{
    // The node example arch_windows_by_sun_46b (data/node_examples/index.json), in a metre model: the west slab's south
    // face gets short hours under the tower's shadow and French windows; the east one keeps the rule's windows.
    using namespace dn::nodes;
    CHECK(loadPack46b());
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/index.json", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string why;
    const auto all = dn::json::parse(ss.str(), &why);
    CHECK(all.has_value());
    if (!all) return;
    const dn::json::Value* graph = nullptr;
    if (const auto* ex = all->get("examples"))
        for (const auto& e : ex->items)
            if (e.str("key") == "arch_windows_by_sun_46b") graph = e.get("graph");
    CHECK(graph);
    if (!graph) return;
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    Graph g;
    const BuildResult b = buildGraph(g, *graph);
    CHECK(b.ok);
    EvalContext ctx;
    ctx.model = &model;
    Evaluator ev(g);
    ev.runAll(ctx);
    auto state = [&](const char* name) { return g.state(findNamedNode(g, name)); };
    for (const char* n : {"hours", "type", "flats"}) {
        const NodeState* s = state(n);
        CHECK(s && s->error.empty());
        if (s && !s->error.empty()) std::printf("  %s: %s\n", n, s->error.c_str());
    }
    const NodeState* t = state("type");
    if (!t || t->outputs.empty() || t->outputs[0].size() != 2) {
        CHECK(false);
        return;
    }
    double southHours[2] = {-1, -1}, southWindow[2] = {0, 0};
    for (int k = 0; k < 2; ++k) {
        const auto* gp = t->outputs[0][size_t(k)].asGeometry();
        const ON_Brep* br = gp && *gp ? ON_Brep::Cast(gp->get()) : nullptr;
        const at::AttrPtr a = gp ? at::attributesOf(*gp) : nullptr;
        const at::Column* h = a ? a->find("sun_hours") : nullptr;
        const at::Column* w = a ? a->find("window") : nullptr;
        CHECK(br && h && w && h->domain == at::Domain::Face && w->domain == at::Domain::Face);
        if (!br || !h || !w) return;
        for (int fi = 0; fi < br->m_F.Count(); ++fi) {
            ON_3dVector n = br->m_F[fi].NormalAt(br->m_F[fi].Domain(0).Mid(), br->m_F[fi].Domain(1).Mid());
            if (br->m_F[fi].m_bRev) n = -n;
            if (n.y < -0.9) southHours[k] = h->numberAt(size_t(fi)), southWindow[k] = w->numberAt(size_t(fi));
        }
    }
    // Glass on the south facades, by slab (area seen from the south).
    double glass[2] = {0, 0};
    const NodeKind* bk = g.kindOf(findNamedNode(g, "flats"));
    const NodeState* fl = state("flats");
    const int gi = bk ? bk->outputIndex("Glass") : -1;
    if (fl && gi >= 0 && size_t(gi) < fl->outputs.size())
        for (const Value& v : fl->outputs[size_t(gi)])
            if (const auto* gp = v.asGeometry(); gp && *gp) {
                if (const ON_Brep* gb = ON_Brep::Cast(gp->get()))
                    for (int fi = 0; fi < gb->m_F.Count(); ++fi) {
                        const ON_BrepFace& face = gb->m_F[fi];
                        ON_3dVector n = face.NormalAt(face.Domain(0).Mid(), face.Domain(1).Mid());
                        if (face.m_bRev) n = -n;
                        const ON_BoundingBox bb = face.BoundingBox();
                        if (n.y < -0.9 && bb.Center().y < -5) glass[bb.Center().x < 0 ? 0 : 1] += (bb.m_max.x - bb.m_min.x) * (bb.m_max.z - bb.m_min.z);
                    }
            }
    std::printf("analysis_46b_windows_example: south faces %.2f h (window %g) west, %.2f h (window %g) east; south glass %.0f vs %.0f m2\n",
                southHours[0], southWindow[0], southHours[1], southWindow[1], glass[0], glass[1]);
    CHECK(southHours[0] < 5 && southHours[1] > 5);
    CHECK(southWindow[0] == 3 && southWindow[1] == -1);
    CHECK(glass[0] > 1.5 * glass[1]);
}

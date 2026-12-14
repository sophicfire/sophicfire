// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE4 (docs/commands/section_cage.md, "CAGE4"): moderate loop density. The density check on a sphere cage that is
// too coarse, moderate and too dense; Points=auto resampling each section by curvature with its named lines, openings'
// edges and caps' corners kept in place; FromRef slicing a simple reference with a hole (the gap filled between the good
// slices along the length, never copied from one neighbour); rings round an opening; fill stations by the angle rule.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>

#include "core/BaseDensity.h"
#include "core/CageStations.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Likeness.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// A quad sphere: a cube's faces cut n x n, pushed out onto the sphere of radius r (all quads; about 90 / n degrees a span).
dn::SubDNet quadSphere(int n, double r)
{
    dn::SubDNet net;
    std::map<std::tuple<long long, long long, long long>, int> at;
    auto pt = [&](ON_3dVector v) {
        const auto k = std::make_tuple(std::llround(v.x * 1e6), std::llround(v.y * 1e6), std::llround(v.z * 1e6));
        if (auto it = at.find(k); it != at.end()) return it->second;
        ON_3dVector u = v;
        u.Unitize();
        net.pts.push_back(ON_3dPoint(0, 0, 0) + r * u);
        return at[k] = int(net.pts.size()) - 1;
    };
    const ON_3dVector axes[3] = {ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1)};
    for (int a = 0; a < 3; ++a)
        for (int sgn : {-1, 1}) {
            const ON_3dVector nrm = double(sgn) * axes[a], u = axes[(a + 1) % 3], v = axes[(a + 2) % 3];
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < n; ++j) {
                    auto c = [&](int ii, int jj) { return pt(nrm + (2.0 * ii / n - 1) * u + (2.0 * jj / n - 1) * v); };
                    std::vector<int> f = {c(i, j), c(i + 1, j), c(i + 1, j + 1), c(i, j + 1)};
                    if (sgn < 0) std::reverse(f.begin(), f.end());
                    net.faces.push_back(f);
                }
        }
    return net;
}

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi, int n = 4)
{
    const std::array<ON_3dPoint, 8> c = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                                         P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return doc.add(*dn::meshBox(c, n, n, n));
}

// A rounded half body along x: 10 stations, 7 points from the roof's centre round to a sill off the plane.
std::string bodyTable()
{
    std::string t;
    for (double x : {0.0, 400.0, 900.0, 1400.0, 1900.0, 2400.0, 2900.0, 3400.0, 3900.0, 4300.0}) {
        const double u = x / 4300.0, w = 800 * (1 - 0.25 * std::pow(2 * u - 1, 2));
        char b[256];
        std::snprintf(b, sizeof b, "%s%g:0,1000;%.1f,990;%.1f,930;%.1f,800;%.1f,600;%.1f,350;%.1f,200", t.empty() ? "" : "/", x, 0.45 * w, 0.8 * w, 0.97 * w, w, 0.98 * w,
                      0.92 * w);
        t += b;
    }
    return t;
}

double maxSpanTurn(const std::vector<ON_3dPoint>& s)
{
    double worst = 0;
    for (size_t i = 1; i + 1 < s.size(); ++i) {
        ON_3dVector a = s[i] - s[i - 1], b = s[i + 1] - s[i];
        if (!a.Unitize() || !b.Unitize()) continue;
        worst = std::max(worst, std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI);
    }
    return worst;
}

}  // namespace

// The density check: a coarse, a moderate and a dense sphere cage; and the row through check base_surface.
TEST(cage4_density_sphere)
{
    const dn::BaseDensityLimits lim;
    const auto coarse = dn::analyzeBaseDensity(quadSphere(2, 500), lim);
    const auto good = dn::analyzeBaseDensity(quadSphere(6, 500), lim);
    const auto dense = dn::analyzeBaseDensity(quadSphere(64, 500), lim);
    std::printf("  coarse: %s\n  good: %s\n  dense: %s\n", dn::baseDensitySummary(coarse, lim).c_str(), dn::baseDensitySummary(good, lim).c_str(),
                dn::baseDensitySummary(dense, lim).c_str());
    CHECK(coarse.ok && good.ok && dense.ok);
    CHECK(coarse.coarseShare > 0.8);
    CHECK(good.goodShare + good.supportShare > 0.85 && good.coarseShare < 0.1 && good.denseShare < 0.1);
    CHECK(good.medianAngle > 8 && good.medianAngle < 20);
    CHECK(dense.denseShare > 0.8);
    // each region says what to do
    int coarseRegions = 0, denseRegions = 0;
    for (const auto& r : coarse.regions) coarseRegions += r.verdict == "too coarse" && has(r.advice, "add a loop");
    for (const auto& r : dense.regions) denseRegions += r.verdict == "too dense" && has(r.advice, "remove a loop");
    CHECK(coarseRegions >= 4);
    CHECK(denseRegions >= 4);
    CHECK(!coarse.advice.empty() && has(coarse.advice.front(), "add a loop"));
    // thresholds are options
    dn::BaseDensityLimits loose;
    loose.coarseDeg = 60;
    CHECK(dn::analyzeBaseDensity(quadSphere(2, 500), loose).coarseShare < 0.2);
    // a size step on a smooth surface is counted
    CHECK(good.gradingSteps == 0);
    // through check base_surface: a "density" row
    dn::Document doc;
    std::string why;
    auto sd = dn::subdOfNet(quadSphere(6, 500), nullptr, &why);
    CHECK(sd != nullptr);
    if (!sd) return;
    const auto id = doc.add(*sd);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    const std::string json = dn::runChecks(doc, q).json();
    CHECK(has(json, "\"density\"") && has(json, "good_share") && has(json, "regions"));
}

// Points=auto: each section resampled by curvature; a named line and an opening's edges stay where they were.
TEST(cage4_points_auto_keeps_named_loops)
{
    dn::CageSpec s;
    std::string why, notes;
    CHECK(dn::cageOption(s, "Table", bodyTable(), why));
    CHECK(dn::cageOption(s, "Crease", "belt@p3:soft", why));
    CHECK(dn::cageOption(s, "Opening", "w@s2-4:p4-6:d40", why));
    const auto before = s.stations;
    CHECK(dn::cageAutoPoints(s, 12, 0, notes, why));
    std::printf("  %s\n", notes.c_str());
    const size_t m = s.stations[0].size();
    for (const auto& st : s.stations) CHECK(st.size() == m);
    CHECK(m > before[0].size());
    // the named line and the opening's edges at the same points as before
    const auto& belt = s.creases[0];
    CHECK(!belt.station);
    for (size_t i = 0; i < s.stations.size(); ++i) {
        CHECK(s.stations[i][size_t(belt.index)].DistanceTo(before[i][3]) < 1e-6);
        CHECK(s.stations[i][size_t(s.openings[0].p0)].DistanceTo(before[i][4]) < 1e-6);
        CHECK(s.stations[i][size_t(s.openings[0].p1)].DistanceTo(before[i][6]) < 1e-6);
        CHECK(s.stations[i].front().DistanceTo(before[i].front()) < 1e-6 && s.stations[i].back().DistanceTo(before[i].back()) < 1e-6);
    }
    // each span turns about the angle asked (the smooth curve through the table, not its corners)
    double worst = 0;
    for (const auto& st : s.stations) worst = std::max(worst, maxSpanTurn(st));
    std::printf("  %zu points a section; the most a span turns: %.1f deg\n", m, worst);
    CHECK(worst < 24);
    // the cage is made from it, and through the command line the table holds the result (Points=auto is not kept)
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr && r.quads == r.faces);
    dn::CageSpec t;
    CHECK(dn::cageOption(t, "Table", bodyTable(), why));
    CHECK(dn::cageOption(t, "Points", "auto:15", why));
    CHECK(t.autoPointsDeg == 15);
    const dn::CageResult r2 = dn::sectionCage(t);
    CHECK(r2.subd != nullptr && has(r2.notes, "Points=auto"));
    // Support=auto: every crease a tight pair
    dn::CageSpec u = s;
    CHECK(dn::cageOption(u, "Crease", "belt@p" + std::to_string(belt.index), why));
    CHECK(dn::cageOption(u, "Support", "auto", why));
    const dn::CageResult r3 = dn::sectionCage(u);
    CHECK(r3.subd != nullptr && has(r3.notes, "support pairs") && r3.points > r.points);
    CHECK(has(dn::cageSpecWords(u), "Support=auto"));
}

// FromRef: a simple reference with a hole in its lower side (an arch with no wheel): the slices there are broken and
// filled between the good slices either side; the cage is made through the command with the arch words suggested.
TEST(cage4_fromref_hole)
{
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    ids.push_back(addBox(doc, P(0, -800, 200), P(1000, 800, 800), 6));
    ids.push_back(addBox(doc, P(1000, -800, 560), P(1600, 800, 800), 6));  // over the hole: no lower side
    ids.push_back(addBox(doc, P(1600, -800, 200), P(4000, 800, 800), 6));
    const dn::TriSoup soup = dn::triSoupOf(doc, ids, 60000);
    dn::RefSectionOptions o;
    o.axis = 0;
    const dn::RefSections S = dn::readRefSections(soup, o);
    std::printf("  %s\n", S.notes.c_str());
    CHECK(S.ok);
    if (!S.ok) return;
    CHECK(S.arches.size() == 1);
    if (!S.arches.empty()) {
        std::printf("  arch %.0f .. %.0f, crown %.0f, bottom %.0f\n", S.arches[0].from, S.arches[0].to, S.arches[0].crown, S.arches[0].bottom);
        CHECK(std::abs(S.arches[0].from - 1000) < 200 && std::abs(S.arches[0].to - 1600) < 200);
    }
    // the section in the hole's middle against the good ones before and after it: its lower side is where theirs is
    const auto a = dn::refSectionAt(S, 700), b = dn::refSectionAt(S, 1300), c = dn::refSectionAt(S, 2000);
    CHECK(a.size() == b.size() && b.size() == c.size() && b.size() > 20);
    double worst = 0;
    for (size_t k = 0; k < b.size(); ++k) {
        const ON_3dPoint mid = 0.5 * (a[k] + c[k]);
        worst = std::max(worst, std::hypot(b[k].y - mid.y, b[k].z - mid.z));
    }
    std::printf("  the hole's section is %.1f from its neighbours' middle at most\n", worst);
    CHECK(worst < 40);
    // its lowest point reaches the bottom, not the hole's upper edge
    double low = 1e9;
    for (const auto& p : b) low = std::min(low, p.z);
    CHECK(low < 300);
    // through the command: FromRef with auto stations and points
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    player.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string& m) {
        said += m + "\n";
        player.commandEnded(false);
    });
    std::string refs;
    for (auto id : ids) refs += (refs.empty() ? "" : ",") + std::to_string(id);
    player.play(dn::commandFileLines("SectionCage Axis=X FromRef=" + refs + " Stations=auto Points=auto"), "test");
    std::printf("  %s\n", said.substr(0, 1500).c_str());
    CHECK(has(said, "a SubD cage") && has(said, "FromRef"));
    CHECK(has(said, "Opening=arch1@"));
    CHECK(has(said, "fill"));
}

// Rings round an opening: concentric loops between the lip and the skin, named, quads only; an arch's lip stays on its
// circle and the rings run outside it.
TEST(cage4_opening_rings)
{
    std::string t;
    for (double x : {0.0, 600.0, 1100.0, 1600.0, 2200.0, 2800.0}) {
        char b[160];
        std::snprintf(b, sizeof b, "%s%g:0,1000;500,980;800,800;820,600;800,200", t.empty() ? "" : "/", x);
        t += b;
    }
    std::string why;
    dn::CageSpec plain, ringed;
    CHECK(dn::cageOption(plain, "Table", t, why));
    CHECK(dn::cageOption(plain, "Cap", "None", why));
    ringed = plain;
    CHECK(dn::cageOption(plain, "Opening", "w@s1-3:p3-4:d50:arch=330:ca=1100:cu=300", why));
    CHECK(dn::cageOption(ringed, "Opening", "w@s1-3:p3-4:d50:arch=330:ca=1100:cu=300:rings=2", why));
    CHECK(has(dn::cageSpecWords(ringed), ":rings=2"));
    const dn::CageResult a = dn::sectionCage(plain), b = dn::sectionCage(ringed);
    CHECK(a.subd != nullptr && b.subd != nullptr);
    if (!a.subd || !b.subd) {
        std::printf("  %s | %s\n", a.why.c_str(), b.why.c_str());
        return;
    }
    std::printf("  plain: %d faces; rings=2: %d faces, max valence %d, %d quads\n", a.faces, b.faces, b.maxValence, b.quads);
    CHECK(b.faces > a.faces);
    CHECK(b.quads == b.faces);
    CHECK(b.maxValence <= 5);
    CHECK(b.loops.count("w.ring1") && b.loops.count("w.ring2") && b.loops.count("w.rim"));
    // the lip on its circle, the first ring outside it
    auto radii = [&](const std::string& loop) {
        std::vector<double> out;
        const auto it = b.loops.find(loop);
        if (it == b.loops.end()) return out;
        for (unsigned id : it->second.vertexIds) {
            const ON_SubDVertex* v = b.subd->VertexFromId(id);
            if (!v || v->ControlNetPoint().y <= 0) continue;
            const ON_3dPoint s = v->SurfacePoint();
            out.push_back(std::hypot(s.x - 1100, s.z - 300));
        }
        return out;
    };
    const auto lip = radii("w.rim"), r1 = radii("w.ring1");
    double lipHi = 0, lipLo = 1e9, r1Lo = 1e9;
    for (double v : lip) lipHi = std::max(lipHi, v), lipLo = std::min(lipLo, v);
    for (double v : r1) r1Lo = std::min(r1Lo, v);
    std::printf("  lip %.0f..%.0f, ring 1 from %.0f\n", lipLo, lipHi, r1Lo);
    CHECK(lipLo > 330 * 0.9 && lipHi < 330 * 1.12);
    CHECK(r1Lo > lipLo);
    // a closed opening in a panel: rings too, poles of valence 5 at most
    dn::CageSpec closed;
    CHECK(dn::cageOption(closed, "Table", t, why));
    CHECK(dn::cageOption(closed, "Opening", "win@s2-3:p1-2:rings=3", why));
    const dn::CageResult c = dn::sectionCage(closed);
    CHECK(c.subd != nullptr && c.maxValence <= 5 && c.loops.count("win.ring3"));
}

// Fill stations by the angle rule: a gap whose lines bend gets stations, a straight one only as many as its length needs.
TEST(cage4_fill_stations)
{
    // lines that run straight from 0 to 1000, then bend round a quarter circle (radius 600) to 1600
    auto sectionAt = [](double a) {
        const double up = a <= 1000 ? 500 : 500 - (600 - std::sqrt(std::max(0.0, 600 * 600 - (a - 1000) * (a - 1000))));
        return std::vector<ON_3dPoint>{P(a, 0, up), P(a, 300, up - 50), P(a, 500, up - 300)};
    };
    std::vector<dn::StationPick> given = {{0, "start", 0}, {1000, "bend", 0}, {1580, "end", 0}};
    const auto out = dn::fillStations(given, sectionAt, 12, 600, 120);
    int straight = 0, bent = 0;
    for (const auto& p : out) {
        if (p.why.rfind("fill", 0) != 0) continue;
        (p.at < 1000 ? straight : bent)++;
    }
    std::printf("  %d fills on the straight gap, %d on the bend\n", straight, bent);
    CHECK(straight == 1);  // 1000 long, 600 at most: two gaps
    CHECK(bent >= 4);      // about 75 deg of turn at 12 a gap
    // the given stations kept with their reasons
    CHECK(std::any_of(out.begin(), out.end(), [](const dn::StationPick& p) { return p.why == "bend"; }));
}

// Crease=NAME@up=Z finds the line by height (the outer half of the middle station); Crease=+... adds to the creases.
TEST(cage4_crease_by_height_and_add)
{
    dn::CageSpec s;
    std::string why;
    CHECK(dn::cageOption(s, "Table", bodyTable(), why));
    CHECK(dn::cageOption(s, "Crease", "belt@p3:soft", why));
    CHECK(dn::cageOption(s, "Crease", "+side@up=350:tight=20", why));
    CHECK(s.creases.size() == 2);
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr && has(r.notes, "side@up=... is the line through point 5"));
    std::string notes;
    dn::cageResolveHeights(s, notes);
    CHECK(s.creases[1].index == 5 && has(dn::cageSpecWords(s), "side@p5"));
    CHECK(!dn::cageOption(s, "Crease", "x@up=", why));
}

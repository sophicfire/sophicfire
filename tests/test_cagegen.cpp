// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card GENERAL (docs/commands/section_cage.md, "GENERAL"): the base-mesh method on subjects that are not cars, a
// pavilion under one shell roof and a twisting sculpture column. What the tools needed: a hole through the body (an
// opening joined to another by a tunnel), caps square to a slanted end station, an arch standing on its sill in a
// closed body, an even point count kept when tight lines add support columns to a capped closed section, a station
// turned about its centre (Rotate=), a named line cut where it turns into an end cap, and outline gaps measured to the
// other outline (not straight up or across) where an outline runs steep.
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Likeness.h"
#include "core/MeshPrimitives.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }

dn::CageSpec specOf(const std::vector<std::pair<std::string, std::string>>& words)
{
    dn::CageSpec s;
    for (const auto& [k, v] : words) {
        std::string why;
        const bool ok = dn::cageOption(s, k, v, why);
        CHECK(ok);
        if (!ok) std::printf("option %s=%s: %s\n", k.c_str(), v.c_str(), why.c_str());
    }
    return s;
}

// A closed round tube along z: `n` points round (radius r), stations at the given heights; the top station on the
// plane z = top + slope * x when slope is not 0.
std::string tubeTable(const std::vector<double>& zs, int n, double r, double slope = 0)
{
    std::string t;
    for (size_t i = 0; i < zs.size(); ++i) {
        if (i) t += "/";
        for (int j = 0; j < n; ++j) {
            const double a = 2 * ON_PI * j / n, x = r * std::cos(a), y = r * std::sin(a);
            const double z = i + 1 == zs.size() && slope != 0 ? zs[i] + slope * x : zs[i];
            char b[96];
            std::snprintf(b, sizeof b, "%s%.3f,%.3f,%.3f", j ? ";" : "", x, y, z);
            t += b;
        }
    }
    return t;
}

int eulerOf(const dn::SubDNet& net)
{
    std::set<std::pair<int, int>> edges;
    for (const auto& f : net.faces)
        for (size_t k = 0; k < f.size(); ++k) edges.insert(dn::SubDNet::key(f[k], f[(k + 1) % f.size()]));
    return int(net.pts.size()) - int(edges.size()) + int(net.faces.size());
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    std::string text(dn::ObjectId id, const std::string& key) const
    {
        for (const auto& [k, v] : doc.find(id)->userStrings)
            if (k == key) return v;
        return {};
    }
};

}  // namespace

// 1. A hole through: two openings on opposite sides of a closed tube, the first with :to= the second, joined by a
// tunnel of quads; the body stays one closed skin of genus 1 (V - E + F = 0), the tunnel named, and the words and the
// history record keep the link.
TEST(cagegen_hole_through_tunnel)
{
    const std::vector<double> zs = {0, 50, 100, 150, 200, 250, 300, 350, 400};
    dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "0"}, {"Table", tubeTable(zs, 16, 100)},
                             {"Opening", "ha@s3-5:p2-6:to=hb,hb@s3-5:p10-14"}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty());
    if (!r.why.empty()) {
        std::printf("%s\n", r.why.c_str());
        return;
    }
    CHECK(r.openEdges == 0);
    CHECK(r.quads == r.faces);
    CHECK(eulerOf(r.net) == 0);
    CHECK(r.loops.count("ha.tunnel") == 1);
    CHECK(has(r.notes, "a hole through to hb"));
    // the tunnel's middle runs through the body: its points well inside the tube's wall
    bool inside = true;
    for (const auto& p : r.net.pts)
        if (std::hypot(p.x, p.y) > 101) inside = false;
    CHECK(inside);
    // words and record
    const std::string w = dn::cageSpecWords(s);
    CHECK(has(w, ":to=hb"));
    dn::CageSpec back;
    std::string why;
    CHECK(dn::parseCageWords(w, back, why));
    bool linked = false;
    for (const auto& o : back.openings)
        if (o.name == "ha" && o.to == "hb") linked = true;
    CHECK(linked);
    dn::HistoryRecord rec;
    dn::cageToRecord(s, rec, false);
    dn::CageSpec back2;
    CHECK(dn::cageFromRecord(rec, back2, why));
    linked = false;
    for (const auto& o : back2.openings)
        if (o.name == "ha" && o.to == "hb") linked = true;
    CHECK(linked);
    // an unknown name is refused when read
    dn::CageSpec bad;
    std::string why2;
    CHECK(!dn::cageOption(bad, "Opening", "ha@s3-5:p2-6:to=no%name", why2));
}

// 2. Caps square to a slanted end station: a column whose top station lies on z = 400 + 0.3 x. The cap's inner points
// lie on that plane (before: square to the axis, 0.3 x off), and the answer says so.
TEST(cagegen_cap_square_to_slanted_end)
{
    const std::vector<double> zs = {0, 50, 150, 250, 350, 400};
    dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "0"}, {"Table", tubeTable(zs, 16, 100, 0.3)}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty());
    if (!r.why.empty()) {
        std::printf("%s\n", r.why.c_str());
        return;
    }
    CHECK(has(r.notes, "made square to its end station"));
    int checked = 0;
    double worst = 0;
    for (const auto& p : r.net.pts) {
        const double rad = std::hypot(p.x, p.y);
        if (p.z < 300 || rad > 70 || std::abs(p.x) < 30) continue;
        worst = std::max(worst, std::abs(p.z - (400 + 0.3 * p.x)));
        ++checked;
    }
    CHECK(checked >= 2);
    CHECK(worst < 3);
    if (worst >= 3) std::printf("cap off its plane by %g\n", worst);
}

// 3. An arch standing on its sill in a closed body (a pavilion's side wall down to the floor): the rim's lowest points
// stay on the floor (the sill) and the others lie on the arch's circle.
TEST(cagegen_arch_on_sill_closed_body)
{
    // a closed box section along x, 14 points round: roof, front wall (y = -500), floor, back wall
    const double sec[14][2] = {{0, 800},   {-250, 800}, {-500, 800}, {-500, 600}, {-500, 400}, {-500, 200}, {-500, 0},
                               {-250, 0},  {0, 0},      {250, 0},    {500, 0},    {500, 400},  {500, 800},  {250, 800}};
    std::string t;
    for (int i = 0; i <= 10; ++i) {
        char b[64];
        std::snprintf(b, sizeof b, "%s%d:", i ? "/" : "", 200 * i);
        t += b;
        for (int j = 0; j < 14; ++j) {
            std::snprintf(b, sizeof b, "%s%g,%g", j ? ";" : "", sec[j][0], sec[j][1]);
            t += b;
        }
    }
    dn::CageSpec s = specOf({{"Axis", "X"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "0"}, {"Table", t}, {"Opening", "arch@s3-7:p4-6:arch=350:ca=1000:cu=0"}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty());
    if (!r.why.empty()) {
        std::printf("%s\n", r.why.c_str());
        return;
    }
    // the rim's points: the named loop's vertices on the SubD
    CHECK(r.loops.count("arch.rim") == 1);
    if (!r.loops.count("arch.rim") || !r.subd) return;
    std::vector<ON_3dPoint> rimPts;
    for (unsigned v : r.loops.at("arch.rim").vertexIds)
        if (const ON_SubDVertex* vx = r.subd->VertexFromId(v)) rimPts.push_back(vx->ControlNetPoint());
    int onSill = 0, onCircle = 0, off = 0;
    for (const ON_3dPoint& p : rimPts) {
        if (std::abs(p.z) < 1) ++onSill;
        else if (std::abs(std::hypot(p.x - 1000, p.z) - 350) < 15) ++onCircle;  // the control points a little outside (the limit rim on the circle)
        else ++off;
    }
    CHECK(onSill >= 2);
    CHECK(onCircle >= 3);
    CHECK(off == 0);
    if (off) std::printf("rim: %d on the sill, %d on the circle, %d off\n", onSill, onCircle, off);
}

// 4. Tight lines on a capped closed section: the support columns make the count odd (a cap needs it even); one more
// column goes into the longest plain span, said.
TEST(cagegen_tight_columns_kept_even)
{
    const std::vector<double> zs = {0, 100, 200, 300};
    dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "0"}, {"Table", tubeTable(zs, 12, 100)}, {"Crease", "edge@p0:tight=5>"}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty());
    if (!r.why.empty()) std::printf("%s\n", r.why.c_str());
    CHECK(r.quads == r.faces);
    CHECK(r.points % 2 == 0);
    CHECK(has(r.notes, "a capped closed section needs an even count"));
}

// 5. A station turned about its centre (Rotate=, a twist), fading over the neighbours with Falloff=.
TEST(cagegen_station_rotate)
{
    Session s;
    const std::vector<double> zs = {0, 100, 200, 300, 400, 500, 600};
    CHECK(s.line("SectionCage Axis=Z Closed=Yes Cap=Both Bulge=0 Table=" + tubeTable(zs, 8, 100)));
    const dn::ObjectId id = s.last();
    auto pointOf = [&](int i, int j) {
        dn::CageSpec spec;
        std::string why;
        if (!dn::parseCageWords(s.text(id, "SectionCage"), spec, why)) return ON_3dPoint::UnsetPoint;
        return spec.stations[size_t(i)][size_t(j)];
    };
    const ON_3dPoint a3 = pointOf(3, 0), a4 = pointOf(4, 0), a6 = pointOf(6, 0);
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Station=3 Rotate=30 Falloff=2"));
    CHECK(has(s.said, "turned 30 degrees"));
    const ON_3dPoint b3 = pointOf(3, 0), b4 = pointOf(4, 0), b6 = pointOf(6, 0);
    auto angle = [](const ON_3dPoint& p) { return std::atan2(p.y, p.x) * 180 / ON_PI; };
    CHECK(std::abs(angle(b3) - angle(a3) - 30) < 0.01);
    CHECK(std::abs(std::hypot(b3.x, b3.y) - std::hypot(a3.x, a3.y)) < 1e-3);
    const double t4 = angle(b4) - angle(a4);
    CHECK(t4 > 1 && t4 < 29);
    CHECK(std::abs(angle(b6) - angle(a6)) < 1e-9);
    // an open half section is refused
    CHECK(s.line("SectionCage Table=0:0,100;50,80;80,0/100:0,100;50,80;80,0/200:0,100;50,80;80,0"));
    const dn::ObjectId half = s.last();
    s.line("SectionCage Id=" + std::to_string(half) + " Station=1 Rotate=10");
    CHECK(has(s.said, "Rotate= turns a whole closed section"));
}

// 6. A named line against a target: the chain is cut where it turns into an end cap (over 55 degrees at a point), so
// the cap's rows do not count as the line's kinks and distance.
TEST(cagegen_line_cut_at_cap_turn)
{
    Session s;
    // a box-like closed body along x, a named line along its top edge (point 1), capped at both ends
    std::string t;
    for (int i = 0; i <= 8; ++i) {
        char b[160];
        std::snprintf(b, sizeof b, "%s%d:0,100;-100,100;-100,0;0,0;100,0;100,100", i ? "/" : "", 100 * i);
        t += b;
    }
    CHECK(s.line("SectionCage Axis=X Closed=Yes Cap=Both Bulge=0 Table=" + t + " Crease=top@p1:tight=5"));
    const dn::ObjectId id = s.last();
    CHECK(s.subd(id) != nullptr);
    dn::LikenessRequest q;
    q.ours = {id};
    q.silhouettes = false;
    q.views = {"side"};
    q.lengthAxis = 0, q.halfAxis = -1;
    dn::LikenessLineSpec l;
    l.name = "top";
    l.oursId = id, l.oursLoop = "top";
    for (int k = 0; k <= 10; ++k) l.refPoints.push_back(P(80 * k, -100, 100));
    l.inViews = {"side"};
    q.lines = {l};
    const dn::LikenessResult r = dn::measureLikeness(s.doc, q);
    CHECK(r.lines.size() == 1);
    if (r.lines.size() != 1) return;
    const dn::LineCompare& c = r.lines[0];
    CHECK(c.hasRef);
    CHECK(c.maxOff < 15);
}

// 7. Outline gaps on a steep outline: ours a column 4 narrower at its upper half than the drawing. Straight down the
// pixel columns between them ours' top is 200 below the drawing's; the outlines are 4 apart, and that is the gap.
TEST(cagegen_gap_measured_to_the_other_outline)
{
    dn::Document doc;
    auto box = [&](ON_3dPoint lo, ON_3dPoint hi) {
        const std::array<ON_3dPoint, 8> c{P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                                          P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
        return doc.add(*dn::meshBox(c, 2, 2, 2));
    };
    const auto a = box(P(-50, -20, 0), P(50, 20, 200)), b = box(P(-46, -20, 200), P(46, 20, 400));
    // the drawing: 0.5 a pixel, 400 x 1000 px, the column x -50..50 (px 100..300), z 0..400 (rows 900..100)
    dn::LikenessImage im;
    im.view = "side";
    im.image.width = 400, im.image.height = 1000;
    im.image.pixels.assign(400 * 1000, 0xffffff);
    for (int y = 100; y < 900; ++y)
        for (int x = 100; x < 300; ++x) im.image.pixels[size_t(y) * 400 + size_t(x)] = 0x303030;
    im.plane = ON_Plane(P(-100, 0, -50), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    im.width = 200, im.height = 500;
    im.path = "side.png";
    dn::LikenessRequest q;
    q.ours = {a, b}, q.images = {im}, q.views = {"side"}, q.lengthAxis = 0, q.halfAxis = -1;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.views.size() == 1 && r.views[0].ok);
    if (r.views.empty()) return;
    double worst = 0;
    for (const auto& g : r.views[0].gaps) worst = std::max(worst, g.maxGap);
    CHECK(worst < 12);
    if (worst >= 12) std::printf("largest gap %g\n", worst);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGEFIX (docs/commands/section_cage.md, "CAGEFIX"): the gaps cards GENERAL and CAGE5 left in SectionCage and in
// check likeness / base_surface. A tall subject's length up z (length_axis z), a soft line the smooth surface passes
// through (:soft:through), the limit fit as an option (Fit=Limit), caps with Round=0, a hole's rings graded to the
// nearest crisp line, a ridge's first point against its target, and the caps' poles where the end face meets the body.
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/ActionLog.h"
#include "core/BaseDensity.h"
#include "core/BaseSurface.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormBase.h"
#include "core/History.h"
#include "core/Likeness.h"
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

// A closed round tube along z: `n` points round, radius r(i) at station i (heights zs), point 0 at +y (angle 90
// degrees), turning anticlockwise seen from above.
template <class Radius>
std::string tube(const std::vector<double>& zs, int n, Radius r)
{
    std::string t;
    for (size_t i = 0; i < zs.size(); ++i) {
        if (i) t += "/";
        for (int j = 0; j < n; ++j) {
            const double a = 0.5 * ON_PI + 2 * ON_PI * j / n;
            char b[96];
            std::snprintf(b, sizeof b, "%s%.3f,%.3f,%.3f", j ? ";" : "", r(int(i)) * std::cos(a), r(int(i)) * std::sin(a), zs[i]);
            t += b;
        }
    }
    return t;
}
std::string tube(const std::vector<double>& zs, int n, double r)
{
    return tube(zs, n, [r](int) { return r; });
}

// The limit point of net point `p` of a cage's SubD (a SubD made from a net numbers its vertices 1, 2, ... in order).
ON_3dPoint limitAt(const dn::CageResult& r, int p)
{
    const ON_SubDVertex* v = r.subd ? r.subd->VertexFromId(unsigned(p + 1)) : nullptr;
    return v ? v->SurfacePoint() : ON_3dPoint::UnsetPoint;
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
};

const std::vector<double> kZs = {0, 100, 200, 300, 400, 500, 600};

}  // namespace

// 0. The limit masks the fit uses are openNURBS's: on a cage with creases, a tight pair, caps and a crease ring every
// net point's mask gives its SubD vertex's limit point.
TEST(cagefix_limit_masks_match_subd)
{
    dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "20"}, {"Table", tube(kZs, 16, [](int i) { return 100.0 + 8 * i; })},
                             {"Crease", "a@p0,b@p8:tight=6,base@s0"}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty() && r.subd);
    if (!r.subd) return;
    const auto lim = dn::cageLimitPoints(r.net);
    // A dart (a crease ending at a point) and a corner have openNURBS's own rules (sector weights), the points two rings round them a little of it: within a millimetre.
    std::set<int> nearDart;
    for (size_t p = 0; p < r.net.pts.size(); ++p)
        if (const ON_SubDVertex* v = r.subd->VertexFromId(unsigned(p + 1)); v && (v->m_vertex_tag == ON_SubDVertexTag::Dart || v->m_vertex_tag == ON_SubDVertexTag::Corner)) nearDart.insert(int(p));
    for (int ring = 0; ring < 2; ++ring) {  // two rings round it
        const std::set<int> now = nearDart;
        for (int p : now)
            if (const ON_SubDVertex* v = r.subd->VertexFromId(unsigned(p + 1)))
                for (unsigned k = 0; k < v->FaceCount(); ++k)
                    if (const ON_SubDFace* f = v->Face(k))
                        for (unsigned t = 0; t < f->EdgeCount(); ++t) nearDart.insert(int(f->Vertex(t)->m_id) - 1);
    }
    double worst = 0, worstDart = 0;
    int counted = 0;
    for (size_t p = 0; p < r.net.pts.size(); ++p) {
        const ON_3dPoint q = limitAt(r, int(p));
        if (!q.IsValid()) continue;
        (nearDart.count(int(p)) ? worstDart : worst) = std::max(nearDart.count(int(p)) ? worstDart : worst, q.DistanceTo(lim[p]));
        ++counted;
    }
    CHECK(counted == int(r.net.pts.size()));
    CHECK(worst < 1e-6);
    CHECK(worstDart < 1.0);
    std::printf("  masks: off by %g (%g at and next to %zu dart and corner point(s))\n", worst, worstDart, nearDart.size());
}

// 1. A tall subject: likeness length_axis z. The side view is Front (x right, z up), the front view Right (y, z), the
// top the plan; a gap on a column's flank at a height is put on the station there and the point that draws that side.
TEST(cagefix_length_axis_z)
{
    Session s;
    // ours: a straight column; the reference: the same column 12 wider from z 300 up
    CHECK(s.line("SectionCage Axis=Z Closed=Yes Cap=Both Bulge=0 Name=ours Table=" + tube(kZs, 16, 100.0)));
    const dn::ObjectId ours = s.last();
    CHECK(s.line("SectionCage Axis=Z Closed=Yes Cap=Both Bulge=0 Name=ref Table=" + tube(kZs, 16, [](int i) { return i >= 3 ? 112.0 : 100.0; })));
    const dn::ObjectId ref = s.last();
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref}, q.lengthAxis = 2, q.halfAxis = -1;
    const dn::LikenessResult r = dn::measureLikeness(s.doc, q);
    CHECK(r.why.empty());
    CHECK(r.lengthAxis == 2);
    CHECK(r.views.size() == 3);
    if (r.views.size() != 3) return;
    const auto& side = r.views[0];
    const auto& top = r.views[1];
    const auto& front = r.views[2];
    CHECK(side.ok && side.uAxis == 0 && side.vAxis == 2);
    CHECK(top.ok && top.uAxis == 0 && top.vAxis == 1);
    CHECK(front.ok && front.uAxis == 1 && front.vAxis == 2);
    CHECK(std::abs(r.length - r.height) < 1e-6);  // the length is the height
    // the flank's gap (rows: start / end) on a station of the upper half, with the point that draws it and the edit
    bool flank = false;
    for (const auto& g : side.gaps)
        if ((g.edge == "start" || g.edge == "end") && !g.over && has(g.region, "station s") && has(g.hint, "Point=") && has(g.hint, "SectionCage Id=" + std::to_string(ours)))
            flank = true;
    CHECK(flank);
    if (!flank)
        for (const auto& g : side.gaps) std::printf("gap %s over=%d region=%s hint=%s\n", g.edge.c_str(), int(g.over), g.region.c_str(), g.hint.c_str());
    // the density row of check base_surface along z
    dn::BaseDensityLimits dl;
    dl.lengthAxis = 2;
    const auto d = dn::analyzeBaseDensity(*s.subd(ours), dl);
    CHECK(d.ok && d.lengthAxis == 2 && d.upAxis == 1);
}

// 2. A soft line the smooth surface passes through (:soft:through): its control points pushed out so the limit
// surface runs through the table's points on it; the other points stay; words, JSON and record keep it.
TEST(cagefix_soft_line_through)
{
    auto make = [&](const std::string& crease) {
        dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "None"}, {"Table", tube(kZs, 16, 100.0)}, {"Crease", crease}});
        return std::make_pair(s, dn::sectionCage(s));
    };
    const auto [s0, plain] = make("ridge@p0:soft");
    const auto [s1, through] = make("ridge@p0:soft:through");
    CHECK(plain.why.empty() && through.why.empty());
    if (!plain.subd || !through.subd) return;
    double missPlain = 0, missThrough = 0, others = 0;
    for (size_t i = 1; i + 1 < through.tableAt.size(); ++i) {
        const int p = through.tableAt[i][0][0];
        const ON_3dPoint want = s1.stations[i][0];
        missPlain = std::max(missPlain, limitAt(plain, plain.tableAt[i][0][0]).DistanceTo(want));
        missThrough = std::max(missThrough, limitAt(through, p).DistanceTo(want));
        for (size_t j = 1; j < through.tableAt[i].size(); ++j)
            others = std::max(others, through.net.pts[size_t(through.tableAt[i][j][0])].DistanceTo(s1.stations[i][j]));
    }
    CHECK(missPlain > 2);       // a circle of 16 points: the limit runs about 2.5 inside
    CHECK(missThrough < 0.05);  // through the table's points
    CHECK(others < 1e-9);       // the rest of the net as the table puts it
    CHECK(through.fitted > 0);
    CHECK(has(through.notes, "smooth surface passes through"));
    // words, JSON, record; :through needs :soft
    const std::string w = dn::cageSpecWords(s1);
    CHECK(has(w, "ridge@p0:soft:through"));
    dn::CageSpec back;
    std::string why;
    CHECK(dn::parseCageWords(w, back, why));
    CHECK(back.creases.size() == 1 && back.creases[0].through && back.creases[0].soft);
    dn::HistoryRecord rec;
    dn::cageToRecord(s1, rec, false);
    dn::CageSpec back2;
    CHECK(dn::cageFromRecord(rec, back2, why));
    CHECK(back2.creases.size() == 1 && back2.creases[0].through);
    dn::CageSpec j;
    CHECK(dn::parseCageJson("{\"axis\": \"z\", \"closed\": true, \"stations\": [[[0,100,0],[-100,0,0],[0,-100,0],[100,0,0]], [[0,100,100],[-100,0,100],[0,-100,100],[100,0,100]]], "
                            "\"creases\": [{\"name\": \"r\", \"point\": 0, \"through\": true}]}",
                            j, why));
    CHECK(j.creases.size() == 1 && j.creases[0].through && j.creases[0].soft);
    dn::CageSpec bad;
    CHECK(!dn::cageOption(bad, "Crease", "r@p0:through", why));
    CHECK(has(why, ":soft:through"));
}

// 3. Fit=Limit: the soft parts' table points on the smooth surface; crisp lines (a crease, a tight pair and its
// support columns), the end stations and the caps as the table puts them. As a command: the words keep it, the record
// too, and Absorb=Yes folds a moved point back as a move of the table point (not the fitted control point).
TEST(cagefix_fit_limit)
{
    auto radius = [](int i) { return 100.0 + 15 * std::sin(0.5 * i); };
    dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "10"}, {"Table", tube(kZs, 16, radius)},
                             {"Crease", "a@p0:tight=5,b@p8"}, {"Fit", "Limit"}});
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.why.empty() && r.subd);
    if (!r.subd) return;
    dn::CageSpec s0 = s;
    s0.fitLimit = false;
    const dn::CageResult r0 = dn::sectionCage(s0);
    double soft = 0, soft0 = 0, crisp = 0, ends = 0;
    for (size_t i = 0; i < r.tableAt.size(); ++i)
        for (size_t j = 0; j < r.tableAt[i].size(); ++j) {
            const int p = r.tableAt[i][j][0];
            const ON_3dPoint want = s.stations[i][j];
            if (i == 0 || i + 1 == r.tableAt.size()) ends = std::max(ends, r.net.pts[size_t(p)].DistanceTo(r0.net.pts[size_t(r0.tableAt[i][j][0])]));
            else if (j == 0 || j == 8) crisp = std::max(crisp, r.net.pts[size_t(p)].DistanceTo(want));
            else soft = std::max(soft, limitAt(r, p).DistanceTo(want)), soft0 = std::max(soft0, limitAt(r0, r0.tableAt[i][j][0]).DistanceTo(want));
        }
    CHECK(soft0 > 1);
    CHECK(soft < 0.2);
    CHECK(crisp < 1e-9);
    CHECK(ends < 1e-9);
    if (soft >= 0.2 || crisp >= 1e-9 || ends >= 1e-9) std::printf("fit: soft %g (before %g), crisp %g, ends %g\n", soft, soft0, crisp, ends);
    // the support columns of the tight line are where they were
    double support = 0;
    for (size_t p = 0; p < r.net.pts.size() && p < r0.net.pts.size(); ++p) {
        bool table = false;
        for (const auto& row : r.tableAt)
            for (const auto& t : row) table = table || t[0] == int(p);
        if (!table) support = std::max(support, r.net.pts[p].DistanceTo(r0.net.pts[p]));
    }
    CHECK(support < 1e-9);
    CHECK(has(r.notes, "Fit=Limit"));
    const std::string w = dn::cageSpecWords(s);
    CHECK(has(w, " Fit=Limit"));
    dn::HistoryRecord rec;
    dn::cageToRecord(s, rec, false);
    dn::CageSpec back;
    std::string why;
    CHECK(dn::cageFromRecord(rec, back, why) && back.fitLimit);
    CHECK(!dn::cageOption(back, "Fit", "maybe", why));
    // absorb: one control point moved by 5 along x: the table point moves by 5, not to where the control point is
    dn::SubDNet moved = r.net;
    const int p = r.tableAt[3][4][0];
    moved.pts[size_t(p)].x += 5;
    dn::CageSpec ab = s;
    int mv = 0;
    CHECK(dn::cageAbsorb(ab, moved, why, &mv));
    CHECK(mv == 1);
    CHECK(std::abs(ab.stations[3][4].x - (s.stations[3][4].x + 5)) < 1e-6);
    CHECK(ab.stations[3][4].DistanceTo(s.stations[3][4] + ON_3dVector(5, 0, 0)) < 1e-6);
    // the command
    Session ses;
    CHECK(ses.line("SectionCage Axis=Z Closed=Yes Cap=Both Bulge=10 Fit=Limit Table=" + tube(kZs, 16, radius) + " Crease=a@p0:tight=5"));
    CHECK(has(ses.said, "Fit=Limit: "));
}

// 5. A round hole beside crisp lines with a ring round its lip: the ring graded to the nearest crisp line (the steps
// from the lip out to it even), its points set back onto the flank; :rg= given keeps the gap asked.
TEST(cagefix_hole_rings_graded)
{
    const std::vector<double> zs = {0, 100, 200, 300, 400, 500, 600, 700, 800};
    // the hole through the column along x: point 0 at +y, 4 at -x, 8 at -y, 12 at +x; ridges at 0 and 8
    auto spec = [&](const std::string& extra) {
        return specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "0"}, {"Table", tube(zs, 16, 200.0)}, {"Crease", "ra@p0:tight=8,rb@p8:tight=8"},
                       {"Opening", "ha@s3-5:p2-6:arch=70:ca=400:cu=0:rings=1" + extra + ":to=hb,hb@s3-5:p10-14:arch=70:ca=400:cu=0:rings=1" + extra}});
    };
    const dn::CageResult g = dn::sectionCage(spec(""));
    const dn::CageResult f = dn::sectionCage(spec(":rg=10"));
    CHECK(g.why.empty() && f.why.empty());
    CHECK(has(g.notes, "graded to the nearest crisp line"));
    CHECK(!has(f.notes, "graded to the nearest crisp line"));
    CHECK(g.closed && g.quads == g.faces);
    // the ring's points: further from the lip than the fixed 10, and on the column's skin (radius 200 within a little)
    auto ringOf = [](const dn::CageResult& r, const char* name, double& meanR, double& skin) {
        meanR = 0, skin = 0;
        const auto it = r.loops.find(name);
        if (it == r.loops.end() || !r.subd) return false;
        int k = 0;
        for (unsigned v : it->second.vertexIds)
            if (const ON_SubDVertex* vx = r.subd->VertexFromId(v)) {
                const ON_3dPoint p = vx->ControlNetPoint();
                meanR += std::hypot(p.z - 400, p.y), skin = std::max(skin, std::abs(std::hypot(p.x, p.y) - 200)), ++k;
            }
        meanR /= std::max(k, 1);
        return k > 0;
    };
    double rg = 0, sg = 0, rf = 0, sf = 0;
    CHECK(ringOf(g, "ha.ring1", rg, sg));
    CHECK(ringOf(f, "ha.ring1", rf, sf));
    CHECK(rg > rf + 15);
    CHECK(sg < 25 && sg < sf);  // snapped back onto the skin (the fixed rings, not snapped, stand 40 off it)
    if (rg <= rf + 15 || sg >= 25) std::printf("ring: graded %g (skin %g), fixed %g (skin %g)\n", rg, sg, rf, sf);
}

// 4. Round=0 caps: a plain round tube capped with Round=0 (with and without a bulge, with CapRows and a tight end ring)
// is a closed SubD of quads; the bulge stands out at the middle by about its size, the rim stays on the end station.
TEST(cagefix_round0_cap)
{
    for (const char* extra : {"", "Bulge=0", "Bulge=40", "Bulge=40 CapRows=2", "Bulge=40 Crease=lip@s6:tight=5"}) {
        dn::CageSpec s = specOf({{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Round", "0"}, {"Table", tube(kZs, 16, 150.0)}});
        std::string why;
        CHECK(dn::parseCageWords(extra, s, why));
        const dn::CageResult r = dn::sectionCage(s);
        CHECK(r.why.empty() && r.subd && r.closed && r.quads == r.faces);
        if (!r.subd) {
            std::printf("Round=0 %s: %s\n", extra, r.why.c_str());
            continue;
        }
        double top = -1e300, rimTop = -1e300;
        for (const auto& p : r.net.pts) {
            top = std::max(top, p.z);
            if (std::abs(std::hypot(p.x, p.y) - 150) < 1e-6) rimTop = std::max(rimTop, p.z);
        }
        CHECK(std::abs(rimTop - 600) < 1e-6);
        const double want = std::string(extra).find("Bulge=40") != std::string::npos ? 40 : s.caps[1].bulge > 0 ? s.caps[1].bulge : 0;
        if (want > 0) CHECK(top > 600 + 0.5 * want && top < 600 + 1.5 * want);
    }
    // Through the command too: one closed SubD.
    Session ss;
    CHECK(ss.line("SectionCage Axis=Z Closed=Yes Cap=Both Round=0 Table=" + tube(kZs, 16, 150.0)));
    const ON_SubD* sd = ss.subd(ss.last());
    CHECK(sd && sd->FaceCount() > 0);
}

// 7. Cap poles: a shaped cap on a closed section is concentric: its four corners (the cap's only poles) lie on the
// end station, and a plain cap with a crisp line arriving past point 1 is a flat grid with its corners on that line.
// check base_surface then finds no pole in the middle of a panel on a plain capped body (a round tube rolling in over
// one row, a rounded box, FORMUSE's hand-held shell and vessel bases).
TEST(cagefix_cap_poles_on_end_ring)
{
    auto midPanel = [](const ON_SubD& sd) {
        dn::BaseSurfaceLimits lim;
        const auto rep = dn::analyzeBaseSurface(sd, lim);
        int mid = 0;
        for (const auto& p : rep.poles) mid += !p.corner;
        return mid;
    };
    // a round tube, a rounded box (a superellipse, 24 points), caps rolling in over rows
    const std::string box = [] {
        std::string t;
        for (size_t i = 0; i < kZs.size(); ++i) {
            if (i) t += "/";
            for (int j = 0; j < 24; ++j) {
                const double a = 0.5 * ON_PI + 2 * ON_PI * j / 24, c = std::cos(a), sn = std::sin(a);
                const double x = 120 * (c < 0 ? -1 : 1) * std::pow(std::abs(c), 0.4), y = 100 * (sn < 0 ? -1 : 1) * std::pow(std::abs(sn), 0.4);
                char b[64];
                std::snprintf(b, sizeof b, "%s%.2f,%.2f,%.1f", j ? ";" : "", x, y, kZs[i]);
                t += b;
            }
        }
        return t;
    }();
    struct Case {
        const char* what;
        std::vector<std::pair<std::string, std::string>> words;
        bool corners = true;  // check base_surface reads its poles as corners
    };
    const std::vector<Case> cases = {
        {"round tube", {{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "40"}, {"Round", "60"}, {"CapRows", "2"}, {"Table", tube(kZs, 16, 150.0)}}},
        // card 58A: was a known case (false): the check now reads the turn over two rings at the end ring
        {"round tube, 24 points, 3 rows", {{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "60"}, {"Round", "80"}, {"CapRows", "3"}, {"Table", tube(kZs, 24, 150.0)}}},
        {"box", {{"Axis", "Z"}, {"Closed", "Yes"}, {"Cap", "Both"}, {"Bulge", "30"}, {"Round", "40"}, {"CapRows", "2"}, {"Table", box}}},
    };
    for (const auto& c : cases) {
        const dn::CageResult r = dn::sectionCage(specOf(c.words));
        CHECK(r.why.empty() && r.subd && r.closed);
        if (!r.subd) continue;
        CHECK(r.caps[0].concentric && r.caps[1].concentric && r.caps[0].rows >= 1);
        CHECK(r.capPoles == 8 && r.capMaxValence <= 5 && r.maxValence <= 5);
        // every pole on an end station
        int off = 0;
        std::vector<int> val(r.net.pts.size(), 0);
        for (const auto& [e, n] : r.net.edges()) ++val[size_t(e.first)], ++val[size_t(e.second)];
        for (size_t v = 0; v < val.size(); ++v)
            if (val[v] != 4 && std::abs(r.net.pts[v].z) > 1e-6 && std::abs(r.net.pts[v].z - 600) > 1e-6) ++off;
        CHECK(off == 0);
        const int mid = midPanel(*r.subd);
        // A smooth round end rolling in over two rows or more: the poles are on the end station, the faces round them
        // turn less than check base_surface's 35 degrees, but within two rings 60 or more (card 58A): corners.
        CHECK(!c.corners || mid == 0);
        if (mid && c.corners) {
            dn::BaseSurfaceLimits lim;
            for (const auto& p : dn::analyzeBaseSurface(*r.subd, lim).poles)
                std::printf("    pole %u val %d at %.1f,%.1f,%.1f corner %d\n", p.vertex, p.valence, p.at.x, p.at.y, p.at.z, int(p.corner));
        }
        std::printf("  %s: %d cap row(s), cap ratio %.2f, spread %.2f, mid-panel poles %d\n", c.what, r.caps[0].rows, r.caps[0].ratio, r.caps[0].spread, mid);
    }
    // FORMUSE's test bases, through the command
    for (const char* which : {"shell", "vessel"}) {
        Session s;
        CHECK(s.line(dn::form::testBaseLine(which)));
        const ON_SubD* sd = s.subd(s.last());
        CHECK(sd != nullptr);
        if (!sd) continue;
        const int mid = midPanel(*sd);
        std::printf("  FORMUSE %s: mid-panel poles %d\n", which, mid);
        CHECK(mid == 0);
    }
}

// 6. A named line against a target traced over part of it (a ridge drawn only where the picture shows it): the line
// runs on into a cap row at its start (a single edge, turned off at the end station). That edge's two points were the
// "nearest piece" to the target's start, too short to compare, so the whole uncut line was compared: its first point
// the cap row's, 20-30 inside the drawn ridge (GENERAL's column: 33.6 at 0 % on both ridges). Now the piece along the
// target is taken.
TEST(cagefix_line_start_not_the_cap_row)
{
    Session s;
    CHECK(s.line("SectionCage Axis=Z Closed=Yes Cap=Both Bulge=0 Round=30 CapRows=1 Crease=ridge@p0:tight=5 Table=" + tube(kZs, 16, 150.0)));
    const dn::ObjectId id = s.last();
    CHECK(s.subd(id) != nullptr);
    // the front drawing (looks along x): 1 mm a pixel, y -100..300 (px 0..400), z 900 at row 0 down to -100 at row 1000
    dn::LikenessImage im;
    im.view = "front";
    im.image.width = 400, im.image.height = 1000;
    im.image.pixels.assign(400 * 1000, 0xffffff);
    im.plane = ON_Plane(ON_3dPoint(0, -100, -100), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1));
    im.width = 400, im.height = 1000;
    im.path = "front.png";
    dn::LikenessRequest q;
    q.ours = {id}, q.images = {im}, q.silhouettes = false, q.views = {"front"}, q.lengthAxis = 2, q.halfAxis = -1;
    dn::LikenessLineSpec l;
    l.name = "ridge";
    l.oursId = id, l.oursLoop = "ridge";
    l.imageView = "front";
    for (int z = 0; z <= 200; z += 10) l.refPixels.push_back(ON_2dPoint(100 + 149, 900 - z));  // the ridge's bottom third, y 149
    q.lines = {l};
    const dn::LikenessResult r = dn::measureLikeness(s.doc, q);
    CHECK(r.lines.size() == 1);
    if (r.lines.size() != 1) return;
    const dn::LineCompare& c = r.lines[0];
    CHECK(c.hasRef);
    CHECK(c.maxOff < 6);
    std::printf("  ridge against the drawn bottom third: %.2f mean, %.2f at most (at %.0f %%)\n", c.meanOff, c.maxOff, 100 * c.maxOffAt);
}


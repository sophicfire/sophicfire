// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE2 (docs/commands/section_cage.md, "CAGE2 完成"): shaped caps, edits that stay in the table (a point, a
// station, a named line, folding moved points back), the mirror plane found wherever the object stands, creases that
// stop mid-panel said, lines first (the table from lengthwise curves), and tight turns (support loops at a radius).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/ActionLog.h"
#include "core/BaseForm.h"
#include "core/BaseSurface.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/MirrorPlane.h"
#include "core/ModelCheck.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }

// A car-like half body along x (nose at x = 0), 16 stations bunched at the ends as an AI client writes them, 9 points
// from the roof's centre round to the floor's centre.
std::string carTable()
{
    const double xs[] = {0, 60, 150, 300, 500, 800, 1200, 1700, 2200, 2700, 3200, 3600, 3900, 4150, 4350, 4450};
    std::string t;
    for (double x : xs) {
        const double u = x / 4450.0;
        const double cab = std::exp(-std::pow((u - 0.55) / 0.2, 2));  // the cabin's rise
        const double w = 880 * (1 - 0.18 * std::pow(2 * u - 1, 4));
        const double top = 920 + 480 * cab, belt = 860;
        const double pts[9][2] = {{0, top},           {0.5 * w * (0.6 + 0.4 * (1 - cab)), top - 15}, {0.78 * w, belt + 0.45 * (top - belt)}, {0.95 * w, belt},
                                  {w, belt - 110},    {w, 480},  {0.96 * w, 260}, {0.7 * w, 200}, {0, 200}};
        char b[64];
        std::snprintf(b, sizeof b, "%g:", x);
        t += (t.empty() ? "" : "/") + std::string(b);
        for (int j = 0; j < 9; ++j) {
            std::snprintf(b, sizeof b, "%s%.1f,%.1f", j ? ";" : "", pts[j][0], pts[j][1]);
            t += b;
        }
    }
    return t;
}

dn::CageSpec carSpec()
{
    dn::CageSpec s;
    std::string why;
    CHECK(dn::cageOption(s, "Table", carTable(), why));
    return s;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::ActionRecorder rec{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    std::string lines() const
    {
        std::string s;
        for (const auto& l : rec.lines()) s += l.macroLine() + "\n";
        return s;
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

// The table's point (station i, point j) as the kept spec has it.
ON_3dPoint keptPoint(const Session& s, dn::ObjectId id, int i, int j)
{
    dn::CageSpec spec;
    std::string why;
    if (!dn::parseCageWords(s.text(id, "SectionCage"), spec, why)) return ON_3dPoint::UnsetPoint;
    return spec.stations[size_t(i)][size_t(j)];
}

// The average turn radius of the limit surface in the plane x = `x`, inside the box [lo, hi] of (y, z): the arc over
// which the section's tangent turns from 10 to 80 degrees of its whole turn, over that turn in radians.
double turnRadius(const ON_SubD& s, double x, ON_2dPoint lo, ON_2dPoint hi)
{
    const ON_Mesh m = dn::subdSurfaceMesh(s, 5);
    std::vector<ON_2dPoint> pts;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int nv = F.IsQuad() ? 4 : 3;
        for (int k = 0; k < nv; ++k) {
            const ON_3dPoint a(m.m_V[F.vi[k]]), b(m.m_V[F.vi[(k + 1) % nv]]);
            if ((a.x - x) * (b.x - x) > 0 || std::abs(a.x - b.x) < 1e-12) continue;
            const double t = (x - a.x) / (b.x - a.x);
            const ON_3dPoint q = a + t * (b - a);
            if (q.y >= lo.x && q.y <= hi.x && q.z >= lo.y && q.z <= hi.y) pts.emplace_back(q.y, q.z);
        }
    }
    if (pts.size() < 6) return -1;
    // Ordered round the corner's inside (lo.x, lo.y): by angle.
    std::sort(pts.begin(), pts.end(), [&](const ON_2dPoint& a, const ON_2dPoint& b) { return std::atan2(a.y - lo.y, a.x - lo.x) < std::atan2(b.y - lo.y, b.x - lo.x); });
    std::vector<ON_2dPoint> q;
    for (const auto& p : pts)
        if (q.empty() || q.back().DistanceTo(p) > 0.3) q.push_back(p);
    std::vector<double> ang, len;
    double L = 0;
    for (size_t i = 1; i < q.size(); ++i) {
        ang.push_back(std::atan2(q[i].y - q[i - 1].y, q[i].x - q[i - 1].x));
        L += q[i].DistanceTo(q[i - 1]);
        len.push_back(L);
    }
    for (size_t i = 1; i < ang.size(); ++i)
        while (ang[i] - ang[i - 1] > ON_PI) ang[i] -= 2 * ON_PI;
    for (size_t i = 1; i < ang.size(); ++i)
        while (ang[i] - ang[i - 1] < -ON_PI) ang[i] += 2 * ON_PI;
    const double a0 = ang.front(), turn = ang.back() - a0;
    double s10 = -1, s80 = -1;
    for (size_t i = 0; i < ang.size(); ++i) {
        const double f = (ang[i] - a0) / turn;
        if (s10 < 0 && f >= 0.1) s10 = len[i];
        if (s80 < 0 && f >= 0.8) s80 = len[i];
    }
    return (s80 - s10) / (0.7 * std::abs(turn));
}

// Sign changes of a polyline's turning in the plane of axes (a, b).
int turnSignChanges(const std::vector<ON_3dPoint>& p, int a, int b)
{
    int last = 0, n = 0;
    double scale = 0;
    for (size_t i = 1; i < p.size(); ++i) scale = std::max(scale, p[i].DistanceTo(p[i - 1]));
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        const double ux = p[i][a] - p[i - 1][a], uy = p[i][b] - p[i - 1][b], vx = p[i + 1][a] - p[i][a], vy = p[i + 1][b] - p[i][b];
        const double c = ux * vy - uy * vx;
        const int sg = c > 1e-6 * scale * scale ? 1 : c < -1e-6 * scale * scale ? -1 : 0;
        if (!sg) continue;
        if (last && sg != last) ++n;
        last = sg;
    }
    return n;
}

}  // namespace

// 1. Shaped caps: a car-like table's caps roll in over graded rows (faces within 2.5x the station spacing next to them),
// quad patches with corner poles of valence 3 only, and the nose's middle ahead of its corners by the bulge.
TEST(cage2_caps_shaped_rounded_nose)
{
    // Plain table, nothing asked: the plain patch would be far coarser than the bunched stations, so rows come in.
    {
        const dn::CageResult r = dn::sectionCage(carSpec());
        if (!r.subd) std::printf("  %s\n", r.why.c_str());
        CHECK(r.subd != nullptr);
        if (!r.subd) return;
        std::printf("  auto: %s\n", dn::cageSummary(r).c_str());
        CHECK(r.quads == r.faces && r.closed);
        CHECK(r.caps[0].shaped && r.caps[1].shaped);
        CHECK(r.caps[0].ratio <= 2.5 && r.caps[1].ratio <= 2.5);
        CHECK(r.capMaxValence <= 5 && r.maxValence <= 5);
        CHECK(r.notes.find("rolls in") != std::string::npos);
    }
    // Shaped: Bulge 160 at the nose, 90 at the tail, the nose dropped, swept in plan.
    dn::CageSpec s = carSpec();
    std::string why;
    CHECK(dn::cageOption(s, "Bulge", "160,90", why));
    CHECK(dn::cageOption(s, "Drop", "40,-30", why));
    CHECK(dn::cageOption(s, "Plan", "0.7", why));
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr);
    if (!r.subd) return;
    std::printf("  shaped: %s\n", dn::cageSummary(r).c_str());
    CHECK(r.caps[0].ratio <= 2.5 && r.caps[1].ratio <= 2.5);
    CHECK(r.capPoles == 8 && r.capMaxValence <= 5);
    CHECK(r.quads == r.faces && r.closed);
    double tip = 1e300, tail = -1e300;
    for (const auto& p : r.net.pts) tip = std::min(tip, p.x), tail = std::max(tail, p.x);
    std::printf("  nose middle %.1f ahead of its rim (bulge 160), tail %.1f (90)\n", 0 - tip, tail - 4450);
    CHECK(std::abs((0 - tip) - 160) <= 16);
    CHECK(std::abs((tail - 4450) - 90) <= 9);
    // The words carry the shape, and read back the same.
    const std::string w = dn::cageSpecWords(s);
    CHECK(has(w, "Bulge=160,90") && has(w, "Drop=40,-30") && has(w, "Plan=0.7"));
    dn::CageSpec back;
    CHECK(dn::parseCageWords(w, back, why));
    const dn::CageResult r2 = dn::sectionCage(back);
    CHECK(r2.subd && r2.faces == r.faces);
    // The record too (set_history_value Bulge ...).
    dn::HistoryRecord rec;
    dn::cageToRecord(s, rec, false);
    dn::CageSpec fromRec;
    CHECK(dn::cageFromRecord(rec, fromRec, why));
    CHECK(fromRec.caps[1].bulge == 90 && fromRec.caps[0].drop == 40);
    // CapRows=0 keeps the plain patch of card CAGE.
    CHECK(dn::cageOption(s, "CapRows", "0", why));
    const dn::CageResult plain = dn::sectionCage(s);
    std::printf("  plain: %s\n", dn::cageSummary(plain).c_str());
    std::printf("  largest area step between neighbouring faces at the cap: plain %.1f, shaped %.1f\n", plain.caps[0].spread, r.caps[0].spread);
    CHECK(plain.subd && !plain.caps[0].shaped && plain.caps[0].ratio > r.caps[0].ratio && plain.caps[0].spread > r.caps[0].spread);
    // A leading-edge curve: the nose's face follows it in the top view.
    dn::CageSpec e = carSpec();
    CHECK(dn::cageOption(e, "StartEdge", "-120,0,600;-100,400,600;-40,800,600", why));
    const dn::CageResult re = dn::sectionCage(e);
    CHECK(re.subd != nullptr);
    double tipE = 1e300;
    for (const auto& p : re.net.pts) tipE = std::min(tipE, p.x);
    std::printf("  edge curve: tip %.1f (curve at -120)\n", tipE);
    CHECK(std::abs(tipE + 120) <= 15);
}

// 2. Edits that stay in the table: a point of a station, a named line with falloff, written into the kept spec (a re-make
// keeps them), and points moved on the cage itself folded back with Absorb=Yes.
TEST(cage2_edits_stay_in_table)
{
    Session s;
    CHECK(s.line("SectionCage Table=" + carTable() + " Crease=belt@p3,shoulder@p4"));
    const dn::ObjectId id = s.last();
    CHECK(s.subd(id) != nullptr);
    if (!s.subd(id)) {
        std::printf("%s", s.said.c_str());
        return;
    }
    const ON_3dPoint p0 = keptPoint(s, id, 5, 3);
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Station=5 Point=3 Move=0,30"));
    const ON_3dPoint p1 = keptPoint(s, id, 5, 3);
    CHECK(std::abs(p1.z - p0.z - 30) < 1e-6 && std::abs(p1.y - p0.y) < 1e-6);
    // The action line is the edit itself (so a replay after a generator's re-run changes the new table the same way).
    CHECK(has(s.lines(), "SectionCage Id=" + std::to_string(id) + " Station=5 Point=3 Move=0,30"));
    // A named line moved along its length: every station's point 4 out by 20 (full), falloff beyond none here.
    const ON_3dPoint b0 = keptPoint(s, id, 8, 4);
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Loop=shoulder Move=20,0"));
    CHECK(std::abs(keptPoint(s, id, 8, 4).y - b0.y - 20) < 1e-6);
    // Around one station with falloff: station 8 full, 9 partly, 11 not.
    const ON_3dPoint c8 = keptPoint(s, id, 8, 3), c9 = keptPoint(s, id, 9, 3), c11 = keptPoint(s, id, 11, 3);
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Loop=belt Station=8 Falloff=2 Move=0,25"));
    CHECK(std::abs(keptPoint(s, id, 8, 3).z - c8.z - 25) < 1e-6);
    const double d9 = keptPoint(s, id, 9, 3).z - c9.z;
    CHECK(d9 > 1 && d9 < 25);
    CHECK(std::abs(keptPoint(s, id, 11, 3).z - c11.z) < 1e-9);
    // A whole station's points given (Station=K Points=across,up;...): not the resampling count Points=N.
    {
        std::string pts;
        for (int j = 0; j < 9; ++j) {
            const ON_3dPoint q = keptPoint(s, id, 3, j);
            char b[64];
            std::snprintf(b, sizeof b, "%s%.1f,%.1f", j ? ";" : "", q.y, q.z + 10);
            pts += b;
        }
        const double z3 = keptPoint(s, id, 3, 2).z;
        CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Station=3 Points=" + pts));
        if (std::abs(keptPoint(s, id, 3, 2).z - z3 - 10) > 0.06) std::printf("%s", s.said.c_str());
        CHECK(std::abs(keptPoint(s, id, 3, 2).z - z3 - 10) < 0.06);
        // Without Station=, a list is said to want one.
        CHECK(!s.line("SectionCage Id=" + std::to_string(id) + " Points=" + pts));
        CHECK(has(s.said, "Station="));
    }
    // A re-make with another option keeps all of it.
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Bulge=120"));
    CHECK(std::abs(keptPoint(s, id, 5, 3).z - p1.z) < 1e-6);
    // A control point moved on the cage itself (as Move or the gumball would), then folded back.
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::parseCageWords(s.text(id, "SectionCage"), spec, why));
    const dn::CageResult r = dn::sectionCage(spec);
    CHECK(r.tableAt.size() == 16 && r.tableAt[2].size() == 9);
    dn::SubDNet net = dn::subdNet(*s.subd(id));
    const auto [a, b] = r.tableAt[2][5];
    CHECK(a >= 0 && b >= 0);
    net.pts[size_t(a)].z += 40, net.pts[size_t(b)].z += 40;
    auto moved = dn::subdWithControlPoints(*s.subd(id), net.pts);
    s.doc.beginUndo("Move");
    s.doc.replace(id, *moved);
    s.doc.endUndo();
    // base_surface says the net is off its table.
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    const std::string j = dn::runChecks(s.doc, q).json();
    CHECK(has(j, "outside its SectionCage table") && has(j, "Absorb=Yes"));
    const double z2 = keptPoint(s, id, 2, 5).z;
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Absorb=Yes"));
    std::printf("  absorb: %s\n", s.said.substr(0, 160).c_str());
    CHECK(has(s.said, "folded back"));
    CHECK(std::abs(keptPoint(s, id, 2, 5).z - z2 - 40) < 1e-6);
    // Moved again and remade without Absorb: said clearly.
    net = dn::subdNet(*s.subd(id));
    net.pts[size_t(a)].z += 15;
    moved = dn::subdWithControlPoints(*s.subd(id), net.pts);
    s.doc.replace(id, *moved);
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Station=1 Move=0,5"));
    CHECK(has(s.said, "outside its table") && has(s.said, "Absorb=Yes"));
}

// 3. The mirror plane wherever the object stands: a symmetric cage moved to y = -2707 and turned 30 degrees about z is
// found symmetric by check base_surface, by the plain symmetry check and by FitBase's frame.
TEST(cage2_symmetry_moved_and_turned)
{
    dn::CageSpec s = carSpec();
    std::string why;
    CHECK(dn::cageOption(s, "Crease", "belt@p3", why));
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr);
    if (!r.subd) return;
    std::unique_ptr<ON_SubD> moved(new ON_SubD(*r.subd));
    ON_Xform turn, shift;
    turn.Rotation(30.0 * ON_PI / 180.0, ON_3dVector::ZAxis, ON_3dPoint(2225, 0, 0));
    shift = ON_Xform::TranslationTransformation(0, -2707, 0);
    moved->Transform(shift * turn);
    const dn::BaseSurfaceReport b = dn::analyzeBaseSurface(*moved, {});
    std::printf("  base_surface: axis %d, error %g, plane %s\n", b.mirrorAxis, b.mirrorError, b.plane.words().c_str());
    CHECK(b.plane.found && !b.half && b.mirrorAxis == 3);
    CHECK(b.mirrorError < 1e-3 * b.diagonal);
    // Only moved (not turned): along y, through y = -2707.
    std::unique_ptr<ON_SubD> shifted(new ON_SubD(*r.subd));
    shifted->Transform(shift);
    const dn::BaseSurfaceReport b2 = dn::analyzeBaseSurface(*shifted, {});
    CHECK(b2.mirrorAxis == 1 && std::abs(b2.plane.origin.y + 2707) < 1e-6);
    CHECK(has(b2.plane.words(), "y = -2707"));
    // FitBase's frame.
    const dn::FormFrame f = dn::formFrameOf(*moved);
    CHECK(f.plane.found && f.mirror == -1);
    const dn::FormFrame f2 = dn::formFrameOf(*shifted);
    CHECK(f2.mirror == 1 && std::abs(f2.mirrorAt + 2707) < 1e-6);
    // FitBase against the cage's own limit surface (moved off the world's plane, a tight line and an open bottom): the
    // box stays, the mirror plane kept.
    {
        dn::CageSpec o = carSpec();
        for (auto& st : o.stations) st.pop_back();  // the bottom open (the last point off the plane)
        CHECK(dn::cageOption(o, "Crease", "belt@p3:tight=20", why));
        const dn::CageResult ro = dn::sectionCage(o);
        CHECK(ro.subd != nullptr);
        if (!ro.subd) return;
        std::unique_ptr<ON_SubD> sh(new ON_SubD(*ro.subd));
        sh->Transform(shift);
        const ON_Mesh lm = dn::subdSurfaceMesh(*sh, 3);
        const dn::TriangleTree tree(dn::trianglesOfMeshes({&lm}));
        dn::FitBaseSettings fs;
        fs.keepCreases = true;
        const dn::FitBaseResult fr = dn::fitBase(*sh, tree, fs);
        CHECK(fr.subd != nullptr);
        if (fr.subd) {
            ON_BoundingBox b0 = lm.BoundingBox(), b1 = dn::subdSurfaceMesh(*fr.subd, 3).BoundingBox();
            std::printf("  FitBase on itself: width %.1f -> %.1f, mean %.2f -> %.2f\n", b0.Diagonal().y, b1.Diagonal().y, fr.meanBefore, fr.meanAfter);
            CHECK(std::abs(b1.Diagonal().y - b0.Diagonal().y) < 0.02 * b0.Diagonal().y);
            CHECK(dn::analyzeBaseSurface(*fr.subd, {}).mirrorAxis == 1);
        }
    }
    // A half model moved and turned: its plane fitted to the open edges.
    dn::CageSpec h = carSpec();
    h.mirror = false;
    const dn::CageResult hr = dn::sectionCage(h);
    std::unique_ptr<ON_SubD> hm(new ON_SubD(*hr.subd));
    hm->Transform(shift * turn);
    const dn::BaseSurfaceReport hb = dn::analyzeBaseSurface(*hm, {});
    std::printf("  half: axis %d half %d error %g\n", hb.mirrorAxis, int(hb.half), hb.mirrorError);
    CHECK(hb.plane.found && hb.half);
    // The plain symmetry check (no plane given) and check base_surface's row.
    dn::Document doc;
    const auto id = doc.add(*moved);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"symmetry"};
    q.tol = 2.0;
    const std::string j = dn::runChecks(doc, q).json();
    std::printf("  symmetry: %s\n", j.substr(0, 300).c_str());
    CHECK(has(j, "symmetric about the plane through"));
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    const std::string j2 = dn::runChecks(doc, q).json();
    CHECK(has(j2, "whole, symmetric about the plane through") && !has(j2, "no mirror plane"));
}

// 5. A crease range that stops in the middle of a panel is said, with a station where it could end.
TEST(cage2_crease_ends_mid_panel_said)
{
    dn::CageSpec s = carSpec();
    std::string why;
    CHECK(dn::cageOption(s, "Crease", "roofedge@p1:s6-10,cowl@s5:p0-3", why));
    CHECK(dn::cageOption(s, "Opening", "wheel_f@s3-5:p5-7:round", why));
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr);
    for (const auto& l : r.danglingEnds) std::printf("  %s\n", l.c_str());
    bool roof = false;
    for (const auto& l : r.danglingEnds) roof = roof || (has(l, "roofedge") && has(l, "station 10") && has(l, "end it at"));
    CHECK(roof);
    // Ended on the cowl ring: that end is fine (a junction), the other still said.
    CHECK(dn::cageOption(s, "Crease", "roofedge@p1:s5-10,cowl@s5:p0-3", why));
    const dn::CageResult r2 = dn::sectionCage(s);
    bool at5 = false, at10 = false;
    for (const auto& l : r2.danglingEnds) std::printf("  2: %s\n", l.c_str());
    for (const auto& l : r2.danglingEnds) at5 = at5 || (has(l, "roofedge") && has(l, "panel at station 5")), at10 = at10 || (has(l, "roofedge") && has(l, "panel at station 10"));
    CHECK(!at5 && at10);
    CHECK(has(r2.notes, "ends in the middle of a panel"));
}

// 6. Lines first: a cage from six fair lengthwise curves; no column turns more than once either way (side and top
// views); a line moved, the cage follows (history).
TEST(cage2_lines_first_fair_columns)
{
    Session s;
    auto curve = [&](auto f) {
        ON_NurbsCurve c(3, false, 4, 6);
        for (int k = 0; k < 6; ++k) {
            const double x = 3000.0 * k / 5;
            c.SetCV(k, f(x));
        }
        c.MakeClampedUniformKnotVector();
        return s.doc.add(c);
    };
    auto S = [](double x) { return std::sin(ON_PI * x / 3000); };
    std::vector<dn::ObjectId> ids = {
        curve([&](double x) { return ON_3dPoint(x, 0, 600 + 300 * S(x)); }),
        curve([&](double x) { return ON_3dPoint(x, 250 + 100 * S(x), 580 + 280 * S(x)); }),
        curve([&](double x) { return ON_3dPoint(x, 500 + 150 * S(x), 400 + 50 * S(x)); }),
        curve([&](double x) { return ON_3dPoint(x, 550 + 150 * S(x), 250); }),
        curve([&](double x) { return ON_3dPoint(x, 450 + 100 * S(x), 80); }),
        curve([&](double x) { return ON_3dPoint(x, 0, 50); }),
    };
    std::string list;
    for (auto id : ids) list += (list.empty() ? "" : ",") + std::to_string(id);
    CHECK(s.line("SectionCage Lines=" + list + " Stations=14 Crease=shoulder@p2"));
    const dn::ObjectId cage = s.last();
    const ON_SubD* c = s.subd(cage);
    CHECK(c != nullptr);
    if (!c) {
        std::printf("%s", s.said.c_str());
        return;
    }
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::parseCageWords(s.text(cage, "SectionCage"), spec, why));
    CHECK(spec.stations.size() == 14 && spec.stations[0].size() == 6);
    const dn::CageResult r = dn::sectionCage(spec);
    int worst = 0;
    for (size_t j = 0; j < 6; ++j) {
        std::vector<ON_3dPoint> col;
        for (size_t i = 0; i < r.tableAt.size(); ++i) col.push_back(r.net.pts[size_t(r.tableAt[i][j][0])]);
        worst = std::max({worst, turnSignChanges(col, 0, 2), turnSignChanges(col, 0, 1)});
    }
    std::printf("  lines first: the most sign changes along a column %d\n", worst);
    CHECK(worst <= 1);
    // History: the shoulder line raised, the cage follows.
    const dn::HistoryRecord* rec = dn::historyOf(*s.doc.find(cage));
    CHECK(rec && rec->parents.size() == 6);
    auto top = [&]() {
        double z = -1e9;
        ON_SubDVertexIterator it(*s.subd(cage));
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex())
            if (std::abs(v->ControlNetPoint().x - 1500) < 200 && v->ControlNetPoint().y > 600) z = std::max(z, v->ControlNetPoint().z);
        return z;
    };
    const double z0 = top();
    std::unique_ptr<ON_Geometry> g(s.doc.find(ids[2])->geometry->Duplicate());
    g->Transform(ON_Xform::TranslationTransformation(0, 0, 60));
    s.doc.beginUndo("move");
    s.doc.replace(ids[2], *g);
    s.doc.endUndo();
    std::printf("  shoulder raised: %.1f -> %.1f\n", z0, top());
    CHECK(top() > z0 + 30);
}

// 7. Tight turns: a shoulder named tight=15 is a smooth turn of about a 15 mm radius on the limit surface; moving the
// line keeps its support loops' gap.
TEST(cage2_tight_turn_radius)
{
    // A box-like section with its shoulder at the corner (500, 500), point 2.
    std::string t;
    for (double x : {0.0, 500.0, 1000.0, 1500.0, 2000.0}) {
        char b[160];
        std::snprintf(b, sizeof b, "%s%g:0,500;300,500;500,500;500,300;500,100;300,0;0,0", t.empty() ? "" : "/", x);
        t += b;
    }
    Session s;
    CHECK(s.line("SectionCage Cap=None Table=" + t + " Crease=shoulder@p2:tight=15"));
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c != nullptr);
    if (!c) {
        std::printf("%s", s.said.c_str());
        return;
    }
    CHECK(has(s.said, "support column"));
    const double r = turnRadius(*c, 1000, ON_2dPoint(400, 400), ON_2dPoint(600, 600));
    std::printf("  tight=15: turn radius %.2f\n", r);
    CHECK(r > 15 * 0.7 && r < 15 * 1.3);
    // Not creased: smooth SubD.
    CHECK(dn::subdNet(*c).creases.empty());
    // The gap at a station: the nearest point to the shoulder's is 15 away.
    auto gapAt = [&](const ON_SubD& sd, const ON_3dPoint& corner) {
        double best = 1e9;
        for (const auto& p : dn::subdNet(sd).pts)
            if (std::abs(p.x - corner.x) < 1e-6 && p.DistanceTo(corner) > 1e-6) best = std::min(best, p.DistanceTo(corner));
        return best;
    };
    // The gap from the radius: 2 R tan(phi / 2), a right angle: 30.
    const double g0 = gapAt(*c, ON_3dPoint(1000, 500, 500));
    std::printf("  gap %.2f\n", g0);
    CHECK(std::abs(g0 - 30) < 1e-6);
    // The line moved out and up: the pair moves with it, its gap set again from the radius at the new angle.
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Loop=shoulder Move=30,40"));
    c = s.subd(id);
    const ON_3dVector u = ON_3dPoint(0, 530, 540) - ON_3dPoint(0, 300, 500), v = ON_3dPoint(0, 500, 300) - ON_3dPoint(0, 530, 540);
    const double phi = std::acos((u * v) / (u.Length() * v.Length()));
    const double g1 = gapAt(*c, ON_3dPoint(1000, 530, 540));
    std::printf("  moved: gap %.2f (2 R tan(phi/2) = %.2f)\n", g1, 30 * std::tan(0.5 * phi));
    CHECK(std::abs(g1 - 30 * std::tan(0.5 * phi)) < 1e-6);
    const double r2 = turnRadius(*c, 1000, ON_2dPoint(420, 430), ON_2dPoint(640, 650));
    std::printf("  moved: turn radius %.2f\n", r2);
    CHECK(r2 > 15 * 0.7 && r2 < 15 * 1.3);
    // A ring (station row) tight too: support stations made, the record and words keep it.
    dn::CageSpec sp;
    std::string why;
    CHECK(dn::cageOption(sp, "Table", t, why));
    CHECK(dn::cageOption(sp, "Crease", "cowl@s2:tight=10", why));
    const dn::CageResult rr = dn::sectionCage(sp);
    CHECK(rr.subd && rr.stations > 5 && has(dn::cageSpecWords(sp), "cowl@s2:tight=10"));
    // The spacing check takes the denser loops at the turn as fine.
    dn::Document doc;
    const auto bid = doc.add(*s.subd(id));
    dn::CheckRequest q;
    q.ids = {bid};
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    const std::string j = dn::runChecks(doc, q).json();
    const size_t at = j.find("\"spacing\"");
    std::printf("  spacing: %s\n", at == std::string::npos ? "?" : j.substr(at, 200).c_str());
    CHECK(at != std::string::npos && !has(j.substr(at, 120), "fail"));
}

// 4. A plan previewed (dry_run) and then run: its N moves are N actions, applied N times, not 2N (the preview's lines
// go with the preview, as the window's plan does with ActionRecorder::takeBack).
TEST(cage2_plan_actions_once)
{
    Session s;
    CHECK(s.line("SectionCage Table=" + carTable()));
    const dn::ObjectId id = s.last();
    CHECK(s.subd(id) != nullptr);
    if (!s.subd(id)) return;
    const ON_3dPoint p0 = dn::subdNet(*s.subd(id)).pts[0];
    const int N = 3;
    auto countMoves = [&]() {
        int n = 0;
        for (const auto& l : s.rec.lines()) n += l.text.rfind("Move", 0) == 0 ? 1 : 0;
        return n;
    };
    auto plan = [&](bool dry) {
        s.rec.flush();
        const dn::ActionRecorder::Mark m = s.rec.mark();
        const dn::Document copy = s.doc;
        for (int k = 0; k < N; ++k) CHECK(s.line("SelID #" + std::to_string(id) + "/v1\nMove 0,0,0 0,0,10"));
        if (dry) {
            s.doc.restoreFrom(copy);
            CHECK(s.rec.takeBack(m) > 0);
            s.rec.flush();  // the restore is no change of its own
        }
    };
    plan(true);
    CHECK(countMoves() == 0);
    plan(false);
    s.rec.flush();
    std::printf("  actions after dry run + run:\n%s", s.lines().c_str());
    CHECK(countMoves() == N);
    const ON_3dPoint p1 = dn::subdNet(*s.subd(id)).pts[0];
    std::printf("  vertex 1 moved %.1f (expected %d)\n", p1.z - p0.z, 10 * N);
    CHECK(std::abs(p1.z - p0.z - 10 * N) < 1e-6);
}

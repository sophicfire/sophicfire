// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE3 (docs/commands/section_cage.md, "CAGE3"): structure lines at the turns. The likeness turns' time limit
// (and the feature lines' joining that made them hang), small separate parts left out, an arch opening whose smooth lip
// runs on the circle it is given (deep enough for a wheel), stations where the outline turns, the structure drawing,
// and the guides' rule (a structure line at every real turn, sized by its radius; no "at most 1 or 2").
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "core/ActionLog.h"
#include "core/CageStations.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FeatureLines.h"
#include "core/Likeness.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi, int n = 4)
{
    const std::array<ON_3dPoint, 8> c = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                                         P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return doc.add(*dn::meshBox(c, n, n, n));
}

// A car-like half body along x (as in test_cage2), 16 stations, 9 points round to the floor's centre (closed bottom).
std::string carTable()
{
    const double xs[] = {0, 60, 150, 300, 500, 800, 1200, 1700, 2200, 2700, 3200, 3600, 3900, 4150, 4350, 4450};
    std::string t;
    for (double x : xs) {
        const double u = x / 4450.0;
        const double cab = std::exp(-std::pow((u - 0.55) / 0.2, 2));
        const double w = 880 * (1 - 0.18 * std::pow(2 * u - 1, 4));
        const double top = 920 + 480 * cab, belt = 860;
        const double pts[9][2] = {{0, top},        {0.5 * w * (0.6 + 0.4 * (1 - cab)), top - 15}, {0.78 * w, belt + 0.45 * (top - belt)}, {0.95 * w, belt},
                                  {w, belt - 110}, {w, 480}, {0.96 * w, 260}, {0.7 * w, 200}, {0, 200}};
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

std::string readFile(const std::string& path)
{
    std::ifstream f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// The limit (smooth) surface points of a named rim's vertices on the +y side, as (x, z) distances from a centre.
std::vector<double> rimRadii(const dn::CageResult& r, const std::string& loop, double cx, double cz)
{
    std::vector<double> out;
    const auto it = r.loops.find(loop);
    if (it == r.loops.end() || !r.subd) return out;
    for (unsigned id : it->second.vertexIds) {
        const ON_SubDVertex* v = r.subd->VertexFromId(id);
        if (!v || v->ControlNetPoint().y <= 0) continue;
        const ON_3dPoint s = v->SurfacePoint();
        out.push_back(std::hypot(s.x - cx, s.z - cz));
    }
    return out;
}

}  // namespace

// 3. The likeness turns on a dense SubD body: done well inside the time limit (the feature lines' joining was the
// hang: thousands of short ridge pieces joined by a loop that restarted from the first line after every join); and a
// tiny limit lists what it left unmeasured instead of dropping it.
TEST(cage3_likeness_turns_time_limit)
{
    dn::Document doc;
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::cageOption(spec, "Table", carTable(), why));
    CHECK(dn::cageOption(spec, "Crease", "belt@p3:tight=20,roof@p1:tight=35", why));
    const dn::CageResult cr = dn::sectionCage(spec);
    CHECK(cr.subd != nullptr);
    if (!cr.subd) return;
    const dn::ObjectId ours = doc.add(*cr.subd);
    // the reference: a stepped body of boxes (a lower body and a cabin), with a small separate part (a plate)
    const dn::ObjectId body = addBox(doc, P(0, -880, 200), P(4450, 880, 860), 6);
    const dn::ObjectId cabin = addBox(doc, P(1500, -600, 860), P(3200, 600, 1400), 6);
    const dn::ObjectId plate = addBox(doc, P(4450, -150, 400), P(4470, 150, 520), 2);
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {body, cabin, plate}, q.turns = true, q.silhouettes = false, q.maxTurns = 12;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  turns on a %d-face cage: %.2f s (turns %.2f s), %zu reference turns, %zu of ours, %d small part(s) left out, %zu not measured\n", cr.faces, secs,
                r.turnsSeconds, r.refTurns.size(), r.oursTurns.size(), r.smallPartsDropped, r.turnsNotMeasured.size());
    CHECK(secs < 10);
    CHECK(!r.refTurns.empty());
    CHECK(r.turnsNotMeasured.empty());
    CHECK(r.smallPartsDropped == 1);
    // no turn of the reference lies on the small plate
    for (const auto& t : r.refTurns) CHECK(!(t.centre.x > 4440 && std::abs(t.centre.y) < 200 && t.centre.z > 380 && t.centre.z < 540));
    // a tiny limit: what was not measured is listed
    q.turnsSeconds = 1e-6;
    const dn::LikenessResult r2 = dn::measureLikeness(doc, q);
    std::printf("  with a tiny limit: %zu item(s) not measured; first: %s\n", r2.turnsNotMeasured.size(),
                r2.turnsNotMeasured.empty() ? "-" : r2.turnsNotMeasured.front().c_str());
    CHECK(!r2.turnsNotMeasured.empty());
    // through the check: the row carries the seconds and the list
    dn::CheckRequest c;
    c.ids = {ours}, c.against = {body, cabin, plate}, c.checks = {"likeness"};
    dn::LikenessRequest lq;
    lq.turns = true, lq.silhouettes = false, lq.turnsSeconds = 1e-6;
    c.likeness = lq;
    const std::string js = dn::runChecks(doc, c).json();
    CHECK(has(js, "\"not_measured\""));
    CHECK(has(js, "\"seconds\""));
    CHECK(has(js, "time limit"));
}

// The feature lines of many short pieces join in about linear time (the joining loop was cubic).
TEST(cage3_feature_lines_join_fast)
{
    // a finely faceted cylinder: every long edge a ridge piece, joined into lines along it
    ON_Mesh m;
    const int na = 96, nl = 400;
    for (int j = 0; j <= nl; ++j)
        for (int i = 0; i < na; ++i) {
            const double a = 2 * ON_PI * i / na;
            // a little uneven, so the facets' turns fall either side of the ridge angle: thousands of short pieces
            const double h = std::sin(i * 12.9898 + j * 78.233) * 43758.5453;
            const double rr = 100 * (1 + 0.004 * (h - std::floor(h) - 0.5));
            m.SetVertex(j * na + i, ON_3dPoint(rr * std::cos(a), rr * std::sin(a), 4000.0 * j / nl));
        }
    for (int j = 0; j < nl; ++j)
        for (int i = 0; i < na; ++i) {
            const int a = j * na + i, b = j * na + (i + 1) % na, c = (j + 1) * na + (i + 1) % na, d = (j + 1) * na + i;
            m.SetTriangle(m.FaceCount(), a, b, c);
            m.SetTriangle(m.FaceCount(), a, c, d);
        }
    dn::FeatureLineSettings fs;
    fs.angle = 25, fs.contrast = 0.5, fs.ridges = true, fs.ridgeAngle = 3.75, fs.minLength = 100, fs.smooth = 0;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::FeatureLineResult fl = dn::extractFeatureLines(m, fs);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  %d mesh edges, %d candidate edges, %zu lines, %d joins: %.2f s\n", fl.meshEdges, fl.candidateEdges, fl.lines.size(), fl.joined, secs);
    CHECK(secs < 8);
}

// 2. An arch opening of a given radius: the smooth lip runs on the circle (not inside it), so a wheel of radius R
// minus its clearance fits; the plain :round ellipse from the rim's box is shallower.
TEST(cage3_opening_arch_depth)
{
    std::string why;
    dn::CageSpec a;
    CHECK(dn::cageOption(a, "Table", carTable(), why));
    CHECK(dn::cageOption(a, "Opening", "wf@s4-6:p4-6:d40:arch=250:ca=850:cu=500", why));
    CHECK(a.openings.size() == 1 && a.openings[0].arch == 250 && a.openings[0].hasArchAlong && a.openings[0].hasArchUp);
    const dn::CageResult ra = dn::sectionCage(a);
    CHECK(ra.subd != nullptr);
    const auto radii = rimRadii(ra, "wf.rim", 850, 500);
    CHECK(radii.size() >= 6);
    double lo = 1e9, hi = 0;
    for (double r : radii) lo = std::min(lo, r), hi = std::max(hi, r);
    std::printf("  arch=250: the lip's limit points %.1f .. %.1f from the centre (%zu points)\n", lo, hi, radii.size());
    CHECK(lo > 250 * 0.95 && hi < 250 * 1.08);
    // the words keep it (a re-made cage and the actions page)
    const std::string w = dn::cageSpecWords(a);
    CHECK(has(w, "arch=250") && has(w, "ca=850") && has(w, "cu=500"));
    dn::CageSpec back;
    CHECK(dn::parseCageWords(w, back, why));
    CHECK(back.openings.size() == 1 && back.openings[0].arch == 250 && back.openings[0].archAlong == 850);
    // the history record keeps it too
    dn::HistoryRecord rec;
    dn::cageToRecord(a, rec, false);
    dn::CageSpec fromRec;
    CHECK(dn::cageFromRecord(rec, fromRec, why));
    CHECK(fromRec.openings.size() == 1 && fromRec.openings[0].arch == 250 && fromRec.openings[0].hasArchUp);
    // the old :round on the same faces: its lip's top is lower than the arch's (the B-spline cuts inside the rim)
    dn::CageSpec b;
    CHECK(dn::cageOption(b, "Table", carTable(), why));
    CHECK(dn::cageOption(b, "Opening", "wf@s4-6:p4-6:d40:round", why));
    const dn::CageResult rb = dn::sectionCage(b);
    auto topOf = [](const dn::CageResult& r) {
        double z = -1e9;
        const auto it = r.loops.find("wf.rim");
        if (it == r.loops.end()) return z;
        for (unsigned id : it->second.vertexIds)
            if (const ON_SubDVertex* v = r.subd->VertexFromId(id)) z = std::max(z, v->SurfacePoint().z);
        return z;
    };
    std::printf("  the lip's top: arch %.1f, round %.1f (the circle's top 750)\n", topOf(ra), topOf(rb));
    CHECK(topOf(ra) > 740);
    CHECK(topOf(ra) > topOf(rb));
    // a bad value is refused with the words it takes
    dn::CageSpec c;
    CHECK(!dn::cageOption(c, "Opening", "wf@s4-6:p4-6:arch=-3", why));
    CHECK(has(why, "arch=R"));
}

// An open-bottom arch (the rim reaching the open lower edge): its two lower points keep their height and stand on the
// circle; the lip over the top runs on the circle.
TEST(cage3_opening_arch_open_bottom)
{
    // 6 stations along x, 5 points from the roof's centre to a sill off the plane (an open bottom)
    std::string t;
    for (double x : {0.0, 600.0, 1100.0, 1600.0, 2200.0, 2800.0}) {
        char b[160];
        std::snprintf(b, sizeof b, "%s%g:0,1000;500,980;800,800;820,600;800,200", t.empty() ? "" : "/", x);
        t += b;
    }
    std::string why;
    dn::CageSpec s;
    CHECK(dn::cageOption(s, "Table", t, why));
    CHECK(dn::cageOption(s, "Cap", "None", why));
    CHECK(dn::cageOption(s, "Opening", "w@s1-3:p3-4:d50:arch=330:ca=1100:cu=300", why));
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr);
    if (!r.subd) {
        std::printf("  %s\n", r.why.c_str());
        return;
    }
    const auto radii = rimRadii(r, "w.rim", 1100, 300);
    double lo = 1e9, hi = 0;
    for (double v : radii) lo = std::min(lo, v), hi = std::max(hi, v);
    std::printf("  open-bottom arch=330: the lip's limit points %.1f .. %.1f from the centre (%zu points)\n", lo, hi, radii.size());
    CHECK(radii.size() >= 4);
    CHECK(lo > 330 * 0.93 && hi < 330 * 1.1);
}

// 1 (the coordinator's addition). Stations where the outline turns: the ends, an arch's edges and middle, the cabin's
// rise and fall, each with its reason; none on the calm stretches.
TEST(cage3_stations_from_outline)
{
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    ids.push_back(addBox(doc, P(0, -800, 200), P(700, 800, 800)));
    ids.push_back(addBox(doc, P(700, -800, 560), P(1300, 800, 800)));  // over an arch: the lower edge rises
    ids.push_back(addBox(doc, P(1300, -800, 200), P(4000, 800, 800)));
    ids.push_back(addBox(doc, P(2000, -700, 800), P(3100, 700, 1300)));  // a cabin
    const dn::TriSoup soup = dn::triSoupOf(doc, ids);
    std::string notes;
    const auto picks = dn::stationsFromOutline(soup, 0, dn::StationPickOptions(), notes);
    std::printf("  %s\n", notes.c_str());
    for (const auto& p : picks) std::printf("    at %.0f: %s\n", p.at, p.why.c_str());
    auto near = [&](double x, const std::string& word) {
        for (const auto& p : picks)
            if (std::abs(p.at - x) < 0.04 * 4000 && has(p.why, word)) return true;
        return false;
    };
    CHECK(near(100, "start end"));
    CHECK(near(3900, "far end"));
    CHECK(near(1000, "middle"));
    CHECK(near(700, "arch"));
    CHECK(near(1300, "arch"));
    CHECK(near(2000, "top outline"));
    CHECK(near(3100, "top outline"));
    // nothing on the calm stretch between the arch and the cabin's rise, or along the roof
    for (const auto& p : picks) CHECK(!(p.at > 1500 && p.at < 1850) && !(p.at > 2250 && p.at < 2850));
    // through SectionCage: Lines= with Stations=auto Ref= puts its stations there and says why
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    player.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    auto line = [&](double y, double z) {
        ON_NurbsCurve c(3, false, 2, 2);
        c.SetCV(0, ON_3dPoint(0, y, z));
        c.SetCV(1, ON_3dPoint(4000, y, z));
        c.MakeClampedUniformKnotVector();
        return doc.add(c);
    };
    const auto l0 = line(0, 900), l1 = line(500, 850), l2 = line(800, 500), l3 = line(700, 200);
    std::string refs;
    for (auto id : ids) refs += (refs.empty() ? "" : ",") + std::to_string(id);
    player.play(dn::commandFileLines("SectionCage Lines=" + std::to_string(l0) + "," + std::to_string(l1) + "," + std::to_string(l2) + "," + std::to_string(l3) +
                                     " Stations=auto Ref=" + refs),
                "test");
    std::printf("  %s", said.substr(0, 900).c_str());
    CHECK(has(said, "stations from the reference's outline"));
    CHECK(has(said, "arch 1's middle"));
}

// The structure drawing: ours at its cage's stations, the reference at its outline's turns, each with sections (a
// centre and a size), turn lines and the other's stations as ticks.
TEST(cage3_structure_drawing)
{
    dn::Document doc;
    dn::CageSpec spec;
    std::string why;
    CHECK(dn::cageOption(spec, "Table", carTable(), why));
    const dn::CageResult cr = dn::sectionCage(spec);
    CHECK(cr.subd != nullptr);
    if (!cr.subd) return;
    const dn::ObjectId ours = doc.add(*cr.subd);
    CHECK(doc.setObjectUserStrings(ours, {{"SectionCage", dn::cageSpecWords(spec)}}));
    const dn::ObjectId body = addBox(doc, P(0, -880, 200), P(4450, 880, 860), 6);
    const dn::ObjectId cabin = addBox(doc, P(1500, -600, 860), P(3200, 600, 1400), 6);
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {body, cabin}, q.turns = true, q.drawing = true, q.views = {"side"};
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.drawings.size() == 2);
    if (r.drawings.size() != 2) return;
    const auto& o = r.drawings[0];
    const auto& f = r.drawings[1];
    std::printf("  ours: %zu sections, %zu turn lines; the reference: %zu sections, %zu turn lines\n", o.sections.size(), o.turnLines.size(), f.sections.size(),
                f.turnLines.size());
    CHECK(o.who == "ours" && f.who == "reference");
    CHECK(o.sections.size() == 16);  // the cage's stations
    CHECK(has(o.sections[3].why, "station s3"));
    CHECK(f.sections.size() >= 4);
    CHECK(!f.turnLines.empty());
    CHECK(o.otherStations.size() == f.sections.size());
    int withLoops = 0;
    for (const auto& s : o.sections) withLoops += !s.loops.empty() && s.up > 0 && s.across > 0;
    CHECK(withLoops >= 14);
}

// 1. The guides: a structure line at every real turn, sized by its radius; density only at the turns; no fixed cap.
TEST(cage3_guide_text)
{
    const std::string mg = readFile(std::string(DNURBS_SOURCE_DIR) + "/data/mcp/modeling_guide.json");
    const std::string cg = readFile(std::string(DNURBS_SOURCE_DIR) + "/data/mcp/command_guides.json");
    CHECK(!mg.empty() && !cg.empty());
    CHECK(!has(mg, "at most 1 or 2 on a car"));
    CHECK(!has(mg, "more than one or two make the loops dense"));
    CHECK(has(mg, "Every real turn of the surface gets a structure line at its place, sized by the reference's turn radius"));
    CHECK(has(mg, "density goes only at the turns"));
    CHECK(has(mg, "Stations=auto"));
    CHECK(has(mg, "the turn report"));
    CHECK(has(mg, "a soft named loop"));
    CHECK(has(mg, "\\\"drawing\\\": true"));
    CHECK(has(mg, "arch=R"));
    CHECK(has(cg, "Card CAGE3: stations where the outline turns"));
    CHECK(has(cg, "Stations=auto Ref=id,id"));
    CHECK(has(cg, "[:arch=R][:ca=A][:cu=U]"));
    CHECK(!has(cg, "keep it sparse (about 9 to 10 stations)"));
}

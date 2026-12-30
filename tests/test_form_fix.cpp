// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FORMFIX (docs/commands/batch61_form_styles.md "FORMUSE 完成", its part "FORMFIX"): what card FORMUSE left on real
// bases. ToNURBS Merge=Yes joins the patches that are one smooth piece into larger surfaces (exactly the same surface,
// creases kept as borders), and the bases are made NURBS that way before the language's steps; a groove across the body
// crosses one just cut along a loop; the vehicle phrase ("blades") no longer gives the paused vehicle language.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/FormBase.h"
#include "core/FormMoves.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/FormStylePhrase.h"
#include "core/Measure.h"
#include "core/PointsFromObjects.h"
#include "core/ToolsFiles.h"
#include "core/SubD.h"
#include "core/nodes/Json.h"
#include "testing.h"

#ifdef DNURBS_GUIDES_WITH_OCCT  // also built into dnurbs_occt_tests: OCCT installed, as in the app
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#ifndef _WIN32
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "core/Check.h"
#ifdef __APPLE__
#include <libproc.h>
#endif
#endif
#endif

namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

// The farthest of a grid of points on each face of `a` from `b`.
double farthestFrom(const ON_Brep& a, const ON_Brep& b)
{
    double worst = 0;
    for (int f = 0; f < a.m_F.Count(); ++f) {
        const ON_Surface* s = a.m_F[f].SurfaceOf();
        if (!s) continue;
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        for (double x : {0.1, 0.5, 0.9})
            for (double y : {0.1, 0.5, 0.9}) {
                const ON_3dPoint p = s->PointAt(du.ParameterAt(x), dv.ParameterAt(y));
                ON_3dPoint q;
                if (dn::closestPointOn(b, p, q)) worst = std::max(worst, p.DistanceTo(q));
            }
    }
    return worst;
}

// In dnurbs_occt_tests: the kernels the app installs at its start.
void asInTheApp()
{
#ifdef DNURBS_GUIDES_WITH_OCCT
    static const bool installed = [] {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::occt::installFaceOps();
        dn::occt::installFeatureRemoval();
        return true;
    }();
    (void)installed;
#endif
}

int unaccounted(const fm::MovesRun& r, std::string& what)
{
    int n = 0;
    for (const auto& s : r.steps)
        if (s.status == "gap" || s.status == "failed") ++n, what += std::to_string(s.index) + " " + s.op + " " + s.status + ": " + s.why + "\n";
    return n;
}

}  // namespace

TEST(formfix_tonurbs_merge_joins_smooth_patches)
{
    for (const char* which : {"vessel", "shell"}) {
        const auto base = fm::testShape(which);
        const ON_SubD* sd = base ? ON_SubD::Cast(base.get()) : nullptr;
        CHECK(sd != nullptr);
        if (!sd) continue;
        const double diag = sd->BoundingBox().Diagonal().Length();
        dn::SubDToBrepStats s0, s1;
        std::string w0, w1;
        const auto t0 = std::chrono::steady_clock::now();
        auto plain = dn::subdToBrep(*sd, 0.001, nullptr, &w0, false, &s0);
        const auto t1 = std::chrono::steady_clock::now();
        auto merged = dn::subdToBrep(*sd, 0.001, nullptr, &w1, true, &s1);
        const auto t2 = std::chrono::steady_clock::now();
        CHECK(plain && merged);
        if (!plain || !merged) continue;
        std::printf("  formfix: the %s base: %d patches -> %d faces (%d merged surfaces, the largest %d patches); %.2f s / %.2f s\n", which,
                    plain->m_F.Count(), merged->m_F.Count(), s1.merged, s1.largest, std::chrono::duration<double>(t1 - t0).count(),
                    std::chrono::duration<double>(t2 - t1).count());
        CHECK(s0.patches == plain->m_F.Count() && s1.patches == s0.patches);
        CHECK(s1.faces == merged->m_F.Count());
        // Far fewer faces: under half.
        CHECK(merged->m_F.Count() * 2 < plain->m_F.Count());
        // Still one closed solid, the same surface (exact, not a fit) and the same volume.
        CHECK(plain->IsSolid());
        CHECK(merged->IsSolid() && merged->IsValid());
        CHECK(w1.empty());
        // Every merged face lies on the patches; the area and volume are the same (nothing left out, nothing added).
        const double d1 = farthestFrom(*merged, *plain);
        std::printf("  formfix:   farthest from the patches %.2g (of %.4g)\n", d1, diag);
        CHECK(d1 < 1e-5 * diag);
        const dn::Measured aa = dn::brepArea(*plain), ab = dn::brepArea(*merged);
        std::printf("  formfix:   area %.6g / %.6g\n", aa.value, ab.value);
        CHECK(aa.value > 0 && std::fabs(aa.value - ab.value) < 1e-5 * aa.value);
        const dn::Measured va = dn::brepVolume(*plain), vb = dn::brepVolume(*merged);
        std::printf("  formfix:   volume %.6g / %.6g\n", va.value, vb.value);
        CHECK(va.value > 0 && std::fabs(va.value - vb.value) < 1e-5 * va.value);
    }
}

TEST(formfix_tonurbs_merge_keeps_creases_as_borders)
{
    // A SubD box with its edges creased: its six sides each one surface (merged), never one across a crease.
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.play(dn::commandFileLines("SubDBox XFaces=8 YFaces=8 ZFaces=8 0,0,0 40,40,0 40"), "test");
    dn::ObjectId box = 0;
    for (const auto& o : doc.objects())
        if (ON_SubD::Cast(o.geometry.get())) box = o.id;
    CHECK(box != 0);
    if (!box) return;
    ON_SubD sd(*ON_SubD::Cast(doc.find(box)->geometry.get()));
    // Crease every edge between two faces turning more than 45 degrees (the box's own edges), corners where three meet.
    {
        ON_SimpleArray<ON_SubDComponentPtr> list, corners;
        ON_SubDEdgeIterator it(sd);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) {
            if (e->FaceCount() != 2) continue;
            if (e->Face(0)->ControlNetCenterNormal() * e->Face(1)->ControlNetCenterNormal() < std::cos(45 * ON_PI / 180))
                list.Append(ON_SubDComponentPtr::Create(e));
        }
        CHECK(list.Count() > 0);
        sd.SetEdgeTags(list, ON_SubDEdgeTag::Crease);
        ON_SubDVertexIterator vit(sd);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) {
            unsigned creases = 0;
            for (unsigned i = 0; i < v->EdgeCount(); ++i) creases += v->Edge(i) && v->Edge(i)->IsCrease() ? 1 : 0;
            if (creases >= 3) corners.Append(ON_SubDComponentPtr::Create(v));
        }
        if (corners.Count()) sd.SetVertexTags(corners.Array(), size_t(corners.Count()), ON_SubDVertexTag::Corner);
        sd.UpdateAllTagsAndSectorCoefficients(true);
    }
    dn::SubDToBrepStats s0, s1;
    auto plain = dn::subdToBrep(sd, 0.001, nullptr, nullptr, false, &s0);
    auto merged = dn::subdToBrep(sd, 0.001, nullptr, nullptr, true, &s1);
    CHECK(plain && merged);
    if (!plain || !merged) return;
    std::printf("  formfix: a creased SubD box: %d patches -> %d faces\n", plain->m_F.Count(), merged->m_F.Count());
    CHECK(merged->m_F.Count() < plain->m_F.Count());
    CHECK(merged->IsSolid());
    // No merged face bends round a crease: each face's normals stay within 45 degrees of its middle's.
    int bent = 0;
    for (int f = 0; f < merged->m_F.Count(); ++f) {
        const ON_Surface* s = merged->m_F[f].SurfaceOf();
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const ON_3dVector mid = s->NormalAt(du.Mid(), dv.Mid());
        for (double x : {0.02, 0.98})
            for (double y : {0.02, 0.98})
                if (s->NormalAt(du.ParameterAt(x), dv.ParameterAt(y)) * mid < std::cos(45 * ON_PI / 180)) ++bent;
    }
    CHECK(bent == 0);
}

TEST(formfix_tonurbs_merge_option)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    std::string last;
    run.onMessage([&](const std::string& m) { last = m; });
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.play(dn::commandFileLines(fm::testBaseLine("vessel")), "test");
    dn::ObjectId base = 0;
    for (const auto& o : doc.objects())
        if (ON_SubD::Cast(o.geometry.get())) base = o.id;
    CHECK(base != 0);
    if (!base) return;
    doc.setSelection({base});
    player.play(dn::commandFileLines("ToNURBS Merge=Yes DeleteInput=No"), "test");
    std::printf("  formfix: ToNURBS Merge=Yes: %s\n", last.c_str());
    CHECK(last.find("Merged ") != std::string::npos && last.find(" patches into ") != std::string::npos);
    const ON_Brep* b = nullptr;
    for (const auto& o : doc.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) b = x;
    CHECK(b && b->IsSolid() && b->m_F.Count() < 200);
    // Remembered; Merge=No gives a patch a quad again.
    doc.setSelection({base});
    player.play(dn::commandFileLines("ToNURBS Merge=No DeleteInput=No"), "test");
    CHECK(last.find("Merged ") == std::string::npos);
}

TEST(formfix_vessel_steps_on_the_merged_base)
{
    // The steps that ran out of time on the 544-patch vessel (rings, a recess, studs) and the bowl whose Boolean did not
    // close: each done in time now (75 s a step: 3 times the app's 25 for a loaded machine), with OCCT as in the app.
    asInTheApp();
    const auto vessel = fm::testShape("vessel");
    CHECK(vessel != nullptr);
    if (!vessel) return;
    const auto loops = fm::testShapeLoops("vessel");
    for (const char* id : {"organic-essentialism", "biomechanical", "restrained-industrial", "dieter-rams"}) {
        Json style, ops;
        std::string why;
        CHECK(dn::style::forms().resolve(id, style, why) && fm::opsOf(style, Json::object(), ops, why));
        fm::RunOptions o;
        o.loops = loops;
        o.cageSpec = fm::testShapeSpec("vessel");
        o.stepSeconds = 75, o.totalSeconds = 240;
        const auto t0 = std::chrono::steady_clock::now();
        const fm::MovesRun r = fm::runMoves(*vessel, ops, style, o);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::string what;
        const int bad = unaccounted(r, what);
        std::printf("  formfix: %s on the vessel (%s): %d of %zu steps done, %d not accounted for, %.1f s\n%s", id,
                    dn::solidBooleaningInstalled() ? "OCCT" : "own kernel", r.done(), r.steps.size(), bad, secs, what.c_str());
        // Never out of time on the merged base; every step done or skipped with OCCT installed (as in the app: the own
        // Boolean still does not close up on some cuts into the vessel, said in the step).
        CHECK(what.find("out of time") == std::string::npos);
        if (dn::solidBooleaningInstalled()) CHECK(bad == 0);
        CHECK(!r.notes.empty() && r.notes.front().find("Merge=Yes") != std::string::npos);
    }
}

TEST(formfix_shell_biomechanical_ribs_58a)
{
    // Card 58A (batch58 new leftover): biomechanical's spine ribs on the shell after Merge=Yes: our own union did not
    // close and OCCT's result came back with a bad loop (m_L[15] not valid); made patch by patch it was fine. Every step
    // done or skipped with OCCT installed, the result a valid solid.
    asInTheApp();
    const auto shell = fm::testShape("shell");
    CHECK(shell != nullptr);
    if (!shell) return;
    Json style, ops;
    std::string why;
    CHECK(dn::style::forms().resolve("biomechanical", style, why) && fm::opsOf(style, Json::object(), ops, why));
    fm::RunOptions o;
    o.loops = fm::testShapeLoops("shell");
    o.cageSpec = fm::testShapeSpec("shell");
    o.stepSeconds = 75, o.totalSeconds = 240;
    const auto t0 = std::chrono::steady_clock::now();
    const fm::MovesRun r = fm::runMoves(*shell, ops, style, o);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::string what;
    const int bad = unaccounted(r, what);
    std::printf("  formfix 58a: biomechanical on the shell (%s): %d of %zu steps done, %d not accounted for, %.1f s\n%s",
                dn::solidBooleaningInstalled() ? "OCCT" : "own kernel", r.done(), r.steps.size(), bad, secs, what.c_str());
    for (const auto& s : r.steps) std::printf("    %d %s %s: %s %s\n", s.index, s.op.c_str(), s.status.c_str(), s.summary.c_str(), s.why.c_str());
    if (dn::solidBooleaningInstalled()) {
        CHECK(bad == 0);
        const ON_Brep* b = r.result ? ON_Brep::Cast(r.result.get()) : nullptr;
        ON_wString log;
        ON_TextLog tl(log);
        const bool valid = b && b->IsValid(&tl);
        if (!valid) std::printf("    not valid: %ls\n", static_cast<const wchar_t*>(log.Left(400)));
        CHECK(valid);
    }
}

TEST(formfix_groove_across_crosses_one_along_a_loop)
{
    // Two split lines on the shell in one step: the first along the base's belt, the second across the body; the second
    // crosses the first. Both paths are the body's contours before either is cut (no longer the second's from the grooved
    // body), Groove bridging the first's gap. Cut through with OCCT's Boolean (as in the app: the own Boolean does not close
    // up where the second groove's walls end on the first's), so done in dnurbs_occt_tests; the order everywhere.
    asInTheApp();
    const auto shell = fm::testShape("shell");
    CHECK(shell != nullptr);
    if (!shell) return;
    Json style = Json::object();
    style.set("id", Json::string("two-grooves"));
    Json ops = Json::array();
    Json g = Json::object();
    g.set("op", Json::string("groove"));
    g.set("count", Json::number(2));
    g.set("width", Json::number(0.06));
    g.set("depth", Json::number(0.08));
    ops.push(g);
    fm::RunOptions o;
    o.loops = fm::testShapeLoops("shell");
    o.stepSeconds = 120, o.totalSeconds = 240;
    const fm::MovesRun r = fm::runMoves(*shell, ops, style, o);
    CHECK(r.steps.size() == 1);
    if (r.steps.size() != 1) return;
    const fm::StepOutcome& s = r.steps[0];
    std::printf("  formfix: two grooves on the shell (%s): %s - %s %s\n", dn::solidBooleaningInstalled() ? "OCCT" : "own kernel", s.status.c_str(), s.summary.c_str(),
                s.why.c_str());
    CHECK(s.summary.find("along the base's loop belt") != std::string::npos && s.summary.find("and across") != std::string::npos);
    // Both contours before the first groove.
    size_t firstGroove = std::string::npos, lastContour = 0;
    int contours = 0;
    for (size_t k = 0; k < s.calls.size(); ++k) {
        if (s.calls[k].find("Contour ") != std::string::npos) lastContour = k, ++contours;
        if (s.calls[k].find("Groove ") != std::string::npos && firstGroove == std::string::npos) firstGroove = k;
    }
    CHECK(contours == 2 && firstGroove != std::string::npos && lastContour < firstGroove);
    if (dn::solidBooleaningInstalled()) {
        CHECK(s.status == "done");
        const ON_Brep* b = r.result ? ON_Brep::Cast(r.result.get()) : nullptr;
        CHECK(b && b->IsSolid());
    }
}

TEST(formfix_phrase_blades_not_the_vehicle_language)
{
    namespace say = dn::form::say;
    for (const char* text : {"hard surface with blades", "硬表面，刀刃一样利落", "sharp-edged hard surface"}) {
        const say::Reading r = say::read(text);
        std::string ids;
        for (const auto& p : r.parts) ids += p.id + " ";
        std::printf("  formfix: \"%s\" -> %s%s\n", text, ids.c_str(), r.ask.c_str());
        CHECK(!r.parts.empty());
        for (const auto& p : r.parts) CHECK(p.id != "automotive-surface" && p.id != "syd-mead");
        CHECK(r.base() == "brutalist-hard-surface");
    }
    // No family: asked, the vehicle language not among the candidates.
    {
        const say::Reading r = say::read("blades");
        CHECK(!r.ask.empty());
        for (const auto& c : r.candidates) CHECK(c != "automotive-surface");
    }
    // Named outright: taken as said (the user's own use), and said to be paused, with the nearest one.
    {
        const say::Reading r = say::read("automotive-surface");
        CHECK(r.base() == "automotive-surface");
        bool said = false;
        for (const auto& n : r.notes) said = said || (n.find("paused") != std::string::npos && n.find("restrained-industrial") != std::string::npos);
        CHECK(said);
    }
}

// Card 77N (batch77_plan.md).
TEST(formfix_77n_recess_not_deeper_than_the_wall)
{
    // A container's recess took its depth as a share of the whole shape: deeper than the wall, it cut through.
    asInTheApp();
    const auto vessel = fm::testShape("vessel");
    CHECK(vessel != nullptr);
    if (!vessel) return;
    for (const char* id : {"brutalist-hard-surface", "scifi-panelling", "syd-mead", "streamline"}) {
        Json style, ops;
        std::string why;
        CHECK(dn::style::forms().resolve(id, style, why) && fm::opsOf(style, Json::object(), ops, why));
        fm::RunOptions o;
        o.loops = fm::testShapeLoops("vessel");
        o.cageSpec = fm::testShapeSpec("vessel");
        o.stepSeconds = 75, o.totalSeconds = 240;
        const auto r = fm::runMoves(*vessel, ops, style, o);
        std::printf("  %s\n%s\n", id, r.report(false).c_str());
        CHECK(r.result && (!ON_Brep::Cast(r.result.get()) || ON_Brep::Cast(r.result.get())->IsSolid()));
        if (r.result) CHECK(fm::pieceCount(*r.result) == 1);
        for (const auto& st : r.steps)
            if (st.op == "recess") CHECK(st.status == "done" || st.status == "skipped");
        // Card 77S: the three that failed here: a joint in the floor of the bays' groove, vents running into each other,
        // three speed lines that ran out of their 75 s.
        for (const auto& st : r.steps)
            if (st.name == "pour joints" || st.name == "vents" || st.name == "speed lines") CHECK(st.status == "done" && st.seconds < 40);
    }
}

#if defined(DNURBS_GUIDES_WITH_OCCT) && !defined(_WIN32)
// 2026-12-23 (docs/commands/batch61_form_styles.md "2026-12-23 现状和修正"): restrained-industrial's split line on the
// S-bent bar never came back. After the groove's Boolean, OCCT's merging of the faces in one surface
// (ShapeUpgrade_UnifySameDomain, which looks at no time limit) ran on with its memory growing: 129 GB in a worker left
// behind. It now runs in a child with limits (occt/OcctStretch.cpp, unifiedInTime) and the step is an answer. The run is
// made in a child of this test with a watch of its own, so that a version without the limit fails here instead of
// taking the machine's memory.
TEST(formopt_split_line_on_the_bent_bar_comes_back)
{
    asInTheApp();
    const auto tube = fm::testShape("tube");
    CHECK(tube != nullptr);
    if (!tube) return;
    std::fflush(stdout);
    const pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid < 0) return;
    if (pid == 0) {
        int code = 3;
        Json style, ops;
        std::string why;
        if (dn::style::forms().resolve("restrained-industrial", style, why) && fm::opsOf(style, Json::object(), ops, why)) {
            const auto r = fm::runMoves(*tube, ops, style, fm::RunOptions{});  // the app's limits: 25 s a step, 70 s a run
            std::printf("%s\n", r.report(false).c_str());
            const ON_Brep* b = r.result ? ON_Brep::Cast(r.result.get()) : nullptr;
            code = b && b->IsSolid() && dn::checkGeometry(*b, 0.001).valid ? 0 : 2;
        }
        std::fflush(stdout);
        _exit(code);
    }
    const double kSeconds = 240, kBytes = 4.0 * 1024 * 1024 * 1024;
    const auto t0 = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    double most = 0;
    bool stopped = false;
    int status = 0;
    for (;;) {
        const pid_t ended = waitpid(pid, &status, WNOHANG);
        if (ended == pid) break;
        if (ended < 0 && errno != EINTR) break;
#ifdef __APPLE__
        rusage_info_v2 use{};
        if (proc_pid_rusage(pid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&use)) == 0) most = std::max(most, double(use.ri_phys_footprint));
#elif defined(__linux__)
        if (std::FILE* f = std::fopen(("/proc/" + std::to_string(pid) + "/smaps_rollup").c_str(), "r")) {  // what it wrote itself
            char line[256];
            double kb = 0;
            while (std::fgets(line, sizeof line, f))
                if (std::sscanf(line, "Private_Dirty: %lf kB", &kb) == 1) most = std::max(most, kb * 1024);
            std::fclose(f);
        }
#endif
        if (seconds() > kSeconds || most > kBytes) {
            kill(pid, SIGKILL);  // this test's own child, by its id
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            stopped = true;
            break;
        }
        usleep(200 * 1000);
    }
    std::printf("  formopt split line on the bent bar: back in %.1f s, the run's own memory at most %.0f MB%s\n", seconds(), most / (1024 * 1024),
                stopped ? " (stopped by the test's watch)" : "");
    CHECK(!stopped);
    CHECK(most < kBytes);
    CHECK(!stopped && WIFEXITED(status) && WEXITSTATUS(status) == 0);  // every step an answer, the result a valid solid
}
#endif

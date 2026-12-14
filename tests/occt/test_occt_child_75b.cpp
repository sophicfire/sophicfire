// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75B (docs/commands/batch75_leftover_fixes.md, 一 2): OCCT's fillet and chamfer run in a child process that is
// thrown away (occt/OcctFillet.h, inChild). A crash there (as ChFi3d_FilBuilder::PerformTwoCorner's segmentation fault on
// a mirrored bowl rim, 61F) or a run past the time limit (OCCT's builders do not always look at the interrupt) is an
// answer "not done" with every edge failed, and this process goes on: Auto then uses Sophicfire's own algorithm. A plain
// fillet through the child gives what OCCT gives in this process.
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <thread>

#include "core/Interrupt.h"
#include "occt/OcctStretch.h"
#include "core/Measure.h"
#include "core/SolidKernel.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

namespace {

double secondsSince(std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

int edgeAt(const ON_Brep& b, const ON_3dPoint& mid)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].PointAt(b.m_E[i].Domain().Mid()).DistanceTo(mid) < 1e-6) return i;
    return -1;
}

}  // namespace

#ifndef _WIN32  // Windows has no fork: there the work goes to SophicfireEdgeWorker, not to a copy of this process (EdgeWorker.cpp)
TEST(occt75b_child_crash_is_an_answer)
{
    const auto t0 = std::chrono::steady_clock::now();
    const dn::OcctEdgeResult r = dn::occt::inChild(
        []() -> dn::OcctEdgeResult {
            std::raise(SIGSEGV);  // as PerformTwoCorner did
            return {};
        },
        {3, 4}, 10);
    CHECK(!r.brep && r.failed == std::vector<int>({3, 4}));
    CHECK(r.why.find("crashed") != std::string::npos && r.why.find("segmentation") != std::string::npos);
    CHECK(secondsSince(t0) < 5);
}

TEST(occt75b_child_time_limit)
{
    const auto t0 = std::chrono::steady_clock::now();
    const dn::OcctEdgeResult r = dn::occt::inChild(
        []() -> dn::OcctEdgeResult {
            for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(100));  // never looks at the interrupt
        },
        {1}, 1.0);
    const double took = secondsSince(t0);
    CHECK(!r.brep && r.failed == std::vector<int>({1}) && r.why.find("longer than 1 s") != std::string::npos);
    CHECK(took > 0.9 && took < 4);
    // The work's interrupt (a form step's time limit) stops it sooner than the child's own limit.
    {
        const auto t1 = std::chrono::steady_clock::now();
        dn::InterruptScope scope(t1 + std::chrono::milliseconds(300), nullptr);
        const dn::OcctEdgeResult s = dn::occt::inChild(
            []() -> dn::OcctEdgeResult {
                for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            },
            {2}, 30);
        CHECK(!s.brep && s.why.find("stopped") != std::string::npos && secondsSince(t1) < 3);
    }
}

TEST(occt75b_child_fillet_same_as_here)
{
    dn::occt::installEdgeRounding();
    const auto box = occt_shapes::box(0, 0, 0, 10, 10, 10);
    const int e = edgeAt(*box, ON_3dPoint(10, 10, 5));
    CHECK(e >= 0);
    if (e < 0) return;
    for (bool chamfer : {false, true}) {
        const dn::OcctEdgeResult here = dn::occt::roundEdges(*box, {e}, 2, chamfer, 0.001);
        const dn::OcctEdgeResult child = dn::occt::inChild([&] { return dn::occt::roundEdges(*box, {e}, 2, chamfer, 0.001); }, {e}, 30);
        CHECK(here.brep && child.brep && child.failed.empty());
        if (!here.brep || !child.brep) continue;
        CHECK(child.brep->m_F.Count() == here.brep->m_F.Count() && child.brep->IsValid());
        CHECK(std::abs(dn::brepVolume(*child.brep).value - dn::brepVolume(*here.brep).value) < 1e-6);
        // Through the installed hook (as FilletEdge's Auto calls it): OCCT made it, in the child.
        const dn::EdgeRoundResult viaHook = dn::roundEdges(*box, {e}, 2, chamfer, 0.001, dn::SolidKernel::OCCT);
        CHECK(viaHook.brep && viaHook.kernel == "OCCT");
    }
    // A crash under Auto: Sophicfire's own algorithm takes over and the edge is still rounded.
    dn::setOcctEdgeRounding([](const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol) {
        return dn::occt::inChild(
            [&]() -> dn::OcctEdgeResult {
                (void)b, (void)size, (void)chamfer, (void)tol;
                std::raise(SIGSEGV);
                return {};
            },
            edges, 10);
    });
    const dn::EdgeRoundResult fallback = dn::roundEdges(*box, {e}, 2, false, 0.001, dn::SolidKernel::Auto);
    CHECK(fallback.brep && fallback.kernel != "OCCT" && fallback.fallback.find("crashed") != std::string::npos);
    dn::occt::installEdgeRounding();
}
#endif

// Card 77L: OCCT's Boolean looks at the time limit too (it did not: one form step's union ran 246 s past its 25).
TEST(occt_77l_boolean_stops_in_time)
{
    const std::unique_ptr<ON_Brep> a(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 20))), b(ON_BrepSphere(ON_Sphere(ON_3dPoint(18, 4, 2), 12)));
    std::string why;
    {
        dn::InterruptScope scope(dn::InterruptScope::Clock::now() - std::chrono::milliseconds(1), nullptr);
        const auto none = dn::occt::booleanSolids(*a, *b, dn::DirectBooleanOp::Union, 0.001, why);
        CHECK(none.empty());
        CHECK(why.find("the time was up") != std::string::npos);
    }
    why.clear();
    const auto one = dn::occt::booleanSolids(*a, *b, dn::DirectBooleanOp::Union, 0.001, why);  // and runs as before without a limit
    CHECK(one.size() == 1 && one[0] && one[0]->IsSolid());
}

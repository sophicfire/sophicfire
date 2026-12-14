// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B: the kernel ladder's fast tasks inside dnurbs_occt_tests (with OCCT, as the app has it): each passes, or is
// in KNOWN_FAILING; a KNOWN_FAILING task that passes now is said (take it off the list). The whole ladder, its timings
// and golden.json are tools/kernel_ladder/run_ladder.py's.
#include <cstdio>

#include "kernel_ladder/Ladder.h"
#include "testing.h"

TEST(occt_kernel_ladder_fast)
{
    ladder::installAppHooks();
    int ran = 0, known = 0, fixed = 0;
    for (const ladder::Task& t : ladder::tasks()) {
        if (!t.fast) continue;
        const ladder::Outcome o = ladder::run(t);
        ++ran;
        known += o.status == "known";
        fixed += o.status == "fixed";
        if (o.status == "fail") {
            std::printf("    %s failed:", t.id.c_str());
            for (const auto& f : o.failures) std::printf(" %s;", f.c_str());
            std::printf("\n");
        }
        if (o.status == "fixed") std::printf("    %s passes now: take it off KNOWN_FAILING\n", t.id.c_str());
        CHECK(o.status != "fail");
    }
    std::printf("    %d fast tasks, %d known failing, %d fixed\n", ran, known, fixed);
}

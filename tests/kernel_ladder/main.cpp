// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B: the kernel ladder's runner. One JSON line per task on stdout (tools/kernel_ladder/run_ladder.py reads
// them, compares them with golden.json and writes docs/内核分层题.md).
//
//   dnurbs_kernel_ladder [--levels 01,05] [--fast] [--only text] [--list]
#include <cstdio>
#include <set>
#include <sstream>
#include <string>

#include "core/File3dm.h"
#include "kernel_ladder/Ladder.h"

int main(int argc, char** argv)
{
    std::set<std::string> levels;
    std::string only;
    bool fast = false, list = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--fast") fast = true;
        else if (a == "--list") list = true;
        else if (a == "--levels" && i + 1 < argc) {
            std::stringstream s(argv[++i]);
            for (std::string l; std::getline(s, l, ',');)
                if (!l.empty()) levels.insert(l.size() == 1 ? "0" + l : l);
        } else if (a == "--only" && i + 1 < argc) only = argv[++i];
        else {
            std::fprintf(stderr, "usage: %s [--levels 01,05] [--fast] [--only text] [--list]\n", argv[0]);
            return 2;
        }
    }
    dn::initOpenNurbs();
    ladder::installAppHooks();
    int failed = 0, ran = 0;
    if (!list) std::printf("{\"meta\":true,\"occt\":%s,\"tasks\":%zu}\n", ladder::haveOcct() ? "true" : "false", ladder::tasks().size());
    for (const ladder::Task& t : ladder::tasks()) {
        if (!levels.empty() && !levels.count(t.level())) continue;
        if (fast && !t.fast) continue;
        if (!only.empty() && t.id.find(only) == std::string::npos) continue;
        if (list) {
            std::printf("%s  %s%s\n", t.id.c_str(), t.what.c_str(), t.fast ? "" : "  (full only)");
            continue;
        }
        const ladder::Outcome o = ladder::run(t);
        ++ran;
        failed += o.status == "fail";
        std::printf("%s\n", ladder::toJson(o, t).c_str());
        std::fflush(stdout);
    }
    if (!list) std::fprintf(stderr, "%d tasks, %d failed (not counting KNOWN_FAILING)\n", ran, failed);
    return failed ? 1 : 0;
}

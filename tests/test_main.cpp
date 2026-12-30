// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>

#include "core/File3dm.h"
#include "testing.h"
#include "timing.h"  // card 56A: ownTempFolder
#ifdef _WIN32
#include "windows/crash.h"
#elif defined(__linux__)
#include "linux/crash.h"
#endif

int main(int argc, char** argv)
{
    // Card 56A: a temporary folder of this run's own. About 160 tests keep files in fixed folders under the temporary
    // folder ("dnurbs_test_54c" ...) and clear them; two test runs side by side (several cards tested at once) cleared
    // each other's. TMPDIR is where the temporary folder is (std::filesystem and Qt read it each time); removed at the end.
    if (argc > 1 && std::string(argv[1]) == "--count") return std::printf("%zu\n", testing::tests().size()), 0;
#ifdef _WIN32
    SetUnhandledExceptionFilter(testing::onCrash);
#elif defined(__linux__)
    if (std::getenv("DNURBS_TEST_SAY")) testing::sayCrashes();
#endif
    const std::filesystem::path ownTmp = testing::ownTempFolder();
    dn::initOpenNurbs();
    // An optional argument runs only the tests whose name contains it.
    const std::string only = argc > 1 ? argv[1] : "";
    // Card 40G: DNURBS_TEST_SLICE=a:b runs only tests a to b-1 (in their order), so the whole suite can run in parts,
    // each process under a memory cap (all of it in one process grows past 2 GB).
    long first = 0, last = -1;
    if (const char* s = std::getenv("DNURBS_TEST_SLICE")) std::sscanf(s, "%ld:%ld", &first, &last);
    // Card 56A: DNURBS_TEST_NAMES=file runs only the tests named there, one a line (the bench run's list of timed tests,
    // tools/bench/run_bench.sh).
    std::set<std::string> named;
    if (const char* f = std::getenv("DNURBS_TEST_NAMES"); f && *f) {
        std::ifstream in(f);
        for (std::string line; std::getline(in, line);)
            if (!line.empty()) named.insert(line);
    }
    std::set<std::string> skipped;  // DNURBS_TEST_SKIP=file: the tests named there left out
    if (const char* f = std::getenv("DNURBS_TEST_SKIP"); f && *f) {
        std::ifstream in(f);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') skipped.insert(line);
        }
    }
    const bool say = std::getenv("DNURBS_TEST_SAY") != nullptr;
    long index = -1;
    for (auto& [name, fn] : testing::tests()) {
        ++index;
        if (index < first || (last >= 0 && index >= last)) continue;
        if (!only.empty() && name.find(only) == std::string::npos) continue;
        if (!named.empty() && !named.count(name)) continue;
        if (skipped.count(name)) continue;
        const int before = testing::failed;
        if (say) {  // tests/windows/run_tests.py: which test runs, said before it can crash
            std::printf("RUN %ld %s\n", index, name.c_str());
            std::fflush(stdout);
        }
        fn();
        std::printf("%s %s\n", testing::failed == before ? "PASS" : "FAIL", name.c_str());
        if (say) std::fflush(stdout);
    }
    std::printf("%d checks, %d failed\n", testing::checks, testing::failed);
    testing::removeOwnTempFolder(ownTmp);
    return testing::failed ? 1 : 0;
}

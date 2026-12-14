// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A tiny test harness: TEST(name) { CHECK(cond); }. No external dependency.

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace testing {

inline int failed = 0;
inline int checks = 0;

inline std::vector<std::pair<std::string, std::function<void()>>>& tests()
{
    static std::vector<std::pair<std::string, std::function<void()>>> t;
    return t;
}

struct Register {
    Register(const char* name, std::function<void()> f) { tests().emplace_back(name, std::move(f)); }
};

}  // namespace testing

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++testing::checks;                                                \
        if (!(cond)) {                                                    \
            ++testing::failed;                                            \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

#define TEST(name)                                                  \
    static void name();                                             \
    static testing::Register register_##name(#name, name);          \
    static void name()

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Windows only: a test program that crashes says where, as places in its own file (its .map names them;
// tests/windows/run_tests.py looks them up).
#include <cstdio>

namespace testing {
inline LONG WINAPI onCrash(EXCEPTION_POINTERS* e)
{
    const auto base = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
    std::printf("CRASH code %08lx at", static_cast<unsigned long>(e->ExceptionRecord->ExceptionCode));
    const auto place = [&](const void* p) {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(p), &m);
        const auto at = reinterpret_cast<unsigned long long>(p);
        if (reinterpret_cast<unsigned long long>(m) == base) std::printf(" %llx", at - base);
        else std::printf(" other+%llx", at - reinterpret_cast<unsigned long long>(m));
    };
    place(e->ExceptionRecord->ExceptionAddress);
    std::fflush(stdout);
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW) {
        void* frames[40];
        const int n = CaptureStackBackTrace(0, 40, frames, nullptr);
        std::printf(" from");
        for (int i = 0; i < n; ++i) place(frames[i]);
    }
    std::printf("\n");
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 139);
    return EXCEPTION_EXECUTE_HANDLER;
}
}  // namespace testing

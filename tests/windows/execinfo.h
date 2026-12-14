// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
inline int backtrace(void**, int) { return 0; }
inline void backtrace_symbols_fd(void* const*, int, int) {}

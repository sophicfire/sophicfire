// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
inline int _NSGetExecutablePath(char*, uint32_t*) { return -1; }  // the tests that start themselves are the Mac's

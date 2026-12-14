// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41E: the wind kinds (WindKinds.cpp), added to the Environment pack's kinds when it is loaded.
#include <cstdint>

#include "sophicfire/NodePlugin.h"

namespace sfenv {
// Wind Field, Streamlines, Wind Comfort; static data, valid while the library is loaded.
const SfKindInfo* windKinds(uint32_t* count);
}  // namespace sfenv

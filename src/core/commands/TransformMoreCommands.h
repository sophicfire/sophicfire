// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveUVN, NudgeUVN, OrientCrvToEdge, FixedLengthCrvEdit, ScaleNU, Splop, Maelstrom
// (docs/commands/transform_uvn_more.md). The commands register themselves (DN_COMMAND); this header is what the
// window shares with MoveUVN: the offsets its sliders show while dragged, and the hook that opens and closes it.

#include <functional>

namespace dn {

// The MoveUVN window's state while a slider is dragged: the offsets the preview shows (not yet applied), and the step
// its sliders are scaled by.
struct UVNLive {
    double u = 0, v = 0, n = 0;
    double step = 1;
};
UVNLive& uvnLive();
// Called with true when MoveUVN starts (the window opens) and false when it ends (the window closes). Unset in tests.
std::function<void(bool open)>& onMoveUVNWindow();

}  // namespace dn

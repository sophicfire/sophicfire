// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Isometric views, OneView, CloseViewport, Zoom1To1, ViewCaptureToFile, ViewCaptureToClipboard
// (docs/commands/iso_views_capture.md). They ask the window to change or draw the active viewport; none changes the
// model, so none is an undo step.

namespace dn {

// The capture options a run starts from: the last ones used (the window keeps them between sessions). Width and Height
// start from the viewport's size each time.
struct ViewCaptureSettings {
    int scale = 1;
    bool transparent = false, grid = false, axes = false;
};
ViewCaptureSettings& rememberedCaptureSettings();

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card document_settings (docs/commands/document_settings.md): Settings > View, the program's view navigation options
// the viewports read (set from the saved settings at start and when the page changes them).

namespace dn {

struct ViewOptions {
    double rotateSpeed = 1.0;   // times the usual turn per pixel dragged
    double zoomSpeed = 1.0;     // times the usual zoom per wheel notch
    bool reverseWheel = false;  // the wheel zooms the other way
    bool reversePan = false;    // a pan drag moves the view, not the model, with the mouse
    bool operator==(const ViewOptions&) const = default;
};

const ViewOptions& viewOptions();
void setViewOptions(const ViewOptions& o);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41C (docs/commands/diagram.md, "分镜变成分步图解"): the storyboard's frames as step diagrams. Each built frame
// keeps the model as it was after it (its checkpoint, card 39X4); a frame's tile is that model compared with the frame
// before: objects added or changed are this step's (red), objects gone are drawn removed (red dashes, faint red), and
// where a mass was replaced (carved, pressed, cut, grown) the old one is the step before (black dashes), what it lost is
// removed and what it gained is this step's. Roles set on objects (Diagram.Role) win; one-step roles (this step's,
// removed, the step before, arrows, drops, guides, labels, sun) show only in the frame they were set or changed in.
// Titles and captions are the frames' own text (title, sentence), which the user edits in the storyboard.

#include <string>
#include <vector>

#include "core/Diagram.h"

namespace dn {

struct FrameCheckpoint;
namespace board {
struct Board;
}

struct DiagramFrame {
    std::string title, caption;
    const FrameCheckpoint* before = nullptr;  // the model before this frame (null: an empty model)
    const FrameCheckpoint* after = nullptr;   // the model after it
};

// One step per frame, compared as above. `tol` is the model's tolerance (booleans); `notes` says what was left out.
// `style` (null: the default) says whether faces laid open by a step are tinted as this step's (DiagramStyle::tintNewFaces).
std::vector<DiagramStep> diagramStepsFromFrames(const std::vector<DiagramFrame>& frames, double tol, std::vector<std::string>* notes = nullptr,
                                                const DiagramStyle* style = nullptr);

struct DiagramStoryboardSteps {
    std::vector<DiagramStep> steps;
    std::vector<int> frames;         // the storyboard frame of each step (0-based)
    std::vector<std::string> notes;  // frames left out (not built, no checkpoint) ...
};
// The built frames of a storyboard (only these frames when `only` is given), from the document's checkpoints.
DiagramStoryboardSteps diagramStepsFromStoryboard(const Document& doc, const board::Board& b, const std::vector<int>& only = {},
                                                  const DiagramStyle* style = nullptr);

// Whether a role shows only in the step it was set or changed in (this step's, removed, the step before, arrows ...).
bool diagramRoleIsOneStep(const std::string& role);

}  // namespace dn

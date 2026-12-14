// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72B (docs/commands/batch72_node_ecosystem.md, "72B 循环和状态"): a loop's kept rounds as storyboard frames (card
// 39X2's board), one frame a round with its picture, so a growth or a subdivision reads as step pictures. The window
// takes the pictures (the rounds' geometry from one view); this part chooses the rounds and writes the board.

#include <string>
#include <vector>

#include "core/Storyboard.h"

namespace dn::board {

// Which of `kept` rounds (0 ... kept - 1) become frames: all of them when there are at most `most`, else `most` spread
// evenly, the first and the last always among them.
std::vector<int> loopFrameRounds(int kept, int most);

struct RoundShot {
    int round = 0;
    std::string png;  // the picture, PNG bytes (base64 is made here)
    std::string what;  // a few words on what that round holds ("9 curves"), may be empty
};
// The board: one built frame per shot ("Round 3"), method "Loop", what it works on `loopName`, state done; the camera
// the pictures were taken from kept as the board's. Made by the user's loop (frames' source "user"), so an AI writing
// the board later keeps them.
Board loopBoard(const std::string& loopName, const std::vector<RoundShot>& shots, const json::Value& camera);

}  // namespace dn::board

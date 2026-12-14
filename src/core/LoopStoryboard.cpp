// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72B: a loop's kept rounds as storyboard frames (LoopStoryboard.h).
#include "core/LoopStoryboard.h"

#include <algorithm>
#include <cmath>

#include "core/NamedViews.h"
#include "core/Tr.h"

namespace dn::board {

std::vector<int> loopFrameRounds(int kept, int most)
{
    std::vector<int> r;
    if (kept <= 0) return r;
    most = std::max(2, most);
    if (kept <= most) {
        for (int i = 0; i < kept; ++i) r.push_back(i);
        return r;
    }
    for (int i = 0; i < most; ++i) {
        const int at = int(std::lround(double(i) * double(kept - 1) / double(most - 1)));
        if (r.empty() || r.back() != at) r.push_back(at);
    }
    return r;
}

Board loopBoard(const std::string& loopName, const std::vector<RoundShot>& shots, const json::Value& camera)
{
    Board b;
    b.kind = "loop";
    b.approach = tr("The rounds of the loop %1, one frame each.", loopName);
    b.why = tr("Made from the rounds the Loop End kept (Keep on).");
    b.source = "user";
    for (const RoundShot& s : shots) {
        Frame f;
        f.title = tr("Round %1", s.round);
        f.does = s.round == 0 ? tr("What comes into the loop.") : tr("After round %1.", s.round);
        if (!s.what.empty()) f.does += " " + s.what;
        f.method = "Loop";
        f.targets = loopName;
        f.source = "user";
        f.built = true;
        f.result = toBase64(std::vector<unsigned char>(s.png.begin(), s.png.end()));
        b.frames.push_back(std::move(f));
    }
    b.state = b.frames.empty() ? "empty" : "done";
    b.camera = camera;
    b.revision = 1;
    return b;
}

}  // namespace dn::board

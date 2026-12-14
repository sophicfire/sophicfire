// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Inset of picked SubD faces with the width following the mouse (docs/commands/inset.md, card 77P): what is inset, the
// width a sight line gives, the result's new edges as they will show, and the change itself.

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"
#include "core/KnifeSkin.h"
#include "core/SubDNet.h"

namespace dn {

struct SubDInsetRegion {
    std::vector<int> faces;
    std::vector<std::pair<int, int>> rim;
};
struct SubDInsetObject {
    ObjectId id = 0;
    std::shared_ptr<const ON_Geometry> geometry;
    SubDNet net;
    KnifeSkin skin;                        // as it shows: the smooth surface or the net
    std::vector<int> picked;               // the faces picked (without their symmetric copies)
    std::vector<SubDInsetRegion> regions;  // with the symmetric copies, joined edge to edge
};
struct SubDInset {
    std::vector<SubDInsetObject> objects;
    double most = 0;  // the widest inset no region folds over at
    int regionCount() const;
    int faceCount() const;
};
// The picked SubD faces as regions to inset.
SubDInset subdInsetOf(const Document& doc);

// The width a sight line gives: the place under it on the region it meets first, taken on the control faces, and how far
// that is from the nearest edge of the region's rim. Beside the regions: from the place of the nearest region's outline,
// so it runs on without a jump (0 off a rim, the width there off a silhouette). Regions seen nearly edge on, when no
// other is: how far the cursor is from the rim on screen, in model units at the rim. `on` gets the place on what shows.
// Not clamped.
double subdInsetWidthAt(const SubDInset& in, const KnifeView& view, const ON_Line& ray,
                        const std::function<double(const ON_3dPoint&)>& pixel, ON_3dPoint* on = nullptr);
// The same for a point given in the model: the nearest place of a region's control faces.
double subdInsetWidthNear(const SubDInset& in, const ON_3dPoint& p);

// `width` held to what the regions take.
double subdInsetHeld(const SubDInset& in, double width);
// The new edges (the ring's inner side, the edges across it, and the region's own inner edges, which move) as they will
// show after the inset; on a smooth surface the rim too, which moves a little.
std::vector<std::vector<ON_3dPoint>> subdInsetLook(const SubDInset& in, double width);
// The inset made; the inner faces are left picked. False with `why`.
bool subdInsetMake(Document& doc, const SubDInset& in, double width, std::string& why);

}  // namespace dn

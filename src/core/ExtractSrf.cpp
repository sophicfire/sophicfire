// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtractSrf.h"

#include <algorithm>

namespace dn {

Extracted extractFaces(const ON_Brep& b, std::vector<int> which)
{
    Extracted out;
    std::sort(which.begin(), which.end());
    which.erase(std::unique(which.begin(), which.end()), which.end());
    std::vector<int> keep;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (std::binary_search(which.begin(), which.end(), fi)) {
            if (ON_Brep* f = b.DuplicateFace(fi, false)) out.faces.push_back(std::unique_ptr<ON_Brep>(f));
        } else {
            keep.push_back(fi);
        }
    }
    if (keep.empty()) return out;
    std::unique_ptr<ON_Brep> rest(b.DuplicateFaces(int(keep.size()), keep.data(), false));
    if (!rest) return out;
    // Pieces no longer touching each other become separate objects.
    ON_SimpleArray<ON_Brep*> parts;
    if (rest->GetConnectedComponents(parts, false) > 0) {
        for (int i = 0; i < parts.Count(); ++i) out.rest.push_back(std::unique_ptr<ON_Brep>(parts[i]));
    } else {
        out.rest.push_back(std::move(rest));
    }
    return out;
}

}  // namespace dn

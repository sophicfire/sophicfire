// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RemoveFeature (docs/commands/remove_feature.md, batch 25 card C): faces of a closed solid taken away and the faces
// round them extended until they meet again, so it stays a closed solid (a fillet, a hole, a boss or a pocket removed).
// The core does not link OCCT: a program built with it installs the way to do it here (src/occt/OcctRemoveFeature.cpp,
// OCCT's defeaturing); without it the command says it needs OCCT.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct RemoveFeatureResult {
    std::unique_ptr<ON_Brep> brep;  // null when it could not be done (the object is then left as it was)
    std::string why;
    std::vector<int> failed;  // faces (indices into b.m_F) that could not be taken away, to show in red
};

struct FeatureRemoval {
    // The faces removed, the neighbours extended to close the solid again.
    std::function<RemoveFeatureResult(const ON_Brep& b, const std::vector<int>& faces, double tol)> remove;
    // The face `face` and the fillet faces tangent to it, one after another (its tangent fillet chain); the face alone
    // when it is not a fillet. Sorted.
    std::function<std::vector<int>(const ON_Brep& b, int face, double tol)> chain;
};
void setFeatureRemoval(FeatureRemoval f);
bool featureRemovalAvailable();

// `faces` of the closed solid `b` removed (the checks first: a closed solid, faces that exist, not all of them; then
// the installed way). Never throws.
RemoveFeatureResult removeFeatures(const ON_Brep& b, const std::vector<int>& faces, double tol);
// The tangent fillet chain of `face` ({face} when nothing is installed or it is not a fillet).
std::vector<int> filletChain(const ON_Brep& b, int face, double tol);

}  // namespace dn

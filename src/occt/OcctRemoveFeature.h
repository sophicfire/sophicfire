// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RemoveFeature with OCCT (docs/commands/remove_feature.md, batch 25 card C): the brep is turned into an OCCT shape
// (OcctConvert), the picked faces removed by OCCT's defeaturing (BRepAlgoAPI_Defeaturing: the faces round them are
// extended until they meet and close the solid), checked by OCCT and brought back. The tangent fillet chain of a face is
// found here too. The core does not link OCCT: the program installs these with dn::setFeatureRemoval.

#include "core/RemoveFeature.h"

namespace dn::occt {

// Never throws.
RemoveFeatureResult removeFaces(const ON_Brep& b, const std::vector<int>& faces, double tol);
// The face and the fillet faces joined to it by tangent edges, one after another: faces that are not flat and bend no
// more gently than 1.5 times the first one's tightest radius. {face} alone when the face is flat. Never throws.
std::vector<int> tangentFilletChain(const ON_Brep& b, int face, double tol);

// dn::setFeatureRemoval({removeFaces, tangentFilletChain}).
void installFeatureRemoval();

}  // namespace dn::occt

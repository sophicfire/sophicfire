// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44A (docs/commands/nodes_scatter.md): scattering points on surfaces, meshes and volumes, and copying geometry
// onto points (KindsScatter.cpp). What the window and Bake need from it is here: block instances a node gives are drawn
// in its preview from the definitions the same node gives (or the model's), and baked with those definitions.
#include <memory>
#include <vector>

#include "core/Meshing.h"
#include "opennurbs.h"

namespace dn {
class Document;
}

namespace dn::nodes::scatter {

// A mesh to draw: every instance among `results` of one colour (instances without a colour of their own: `coloured`
// false) with its definition's members meshed and put in place. Curves among the members come as `curves`.
struct InstanceDraw {
    std::shared_ptr<DisplayMesh> mesh;
    std::vector<std::shared_ptr<const ON_Curve>> curves;
    bool coloured = false;
    ON_Color colour;
};
// The block instances among `results` (a node's results), their definitions looked up first among the block
// definitions in `results` (a node that gives both, as Copy to Points with Mode instances), then in `model` (may be
// null). One level of nesting is drawn. Instances whose definition is nowhere are left out. True when there were any.
bool instancePreview(const std::vector<std::shared_ptr<const ON_Geometry>>& results, const Document* model, std::vector<InstanceDraw>& out);

}  // namespace dn::nodes::scatter

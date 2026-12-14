// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39N (docs/commands/batch39_plan.md): the MCP tool reference_mesh, a mesh (from an image-to-3D service, a scan,
// another program) used as a reference mass: import it (.glb / .gltf / .obj / .stl) as a reference, mark or unmark
// references, align and size them, fit planes / cylinders / spheres / cones on regions, list the big regions. Each op is
// a DNURBS command run as run_command runs it (Import, SetReference, AlignReference, MeshFit, MeshRegions), so the user
// sees it, it is one undo step and the permissions are run_command's. DNURBS makes no meshes from images and connects
// to no generating service: that is the user's or the AI client's.
//
// Kept apart from McpBridge.cpp (a few hook lines there).

#include <functional>
#include <optional>
#include <vector>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace dnmcp::mesh {

using CallTool = std::function<QJsonObject(const QString&, const QJsonObject&)>;

QJsonObject tool();
// Card 39Y: reference_mesh and mesh_skeleton (a mesh's centre lines and sections: MeshSkeleton, MeshSections).
std::vector<QJsonObject> tools();
struct Example {
    const char* tool;
    const char* arguments;
    const char* note;
};
const std::vector<Example>& examples();
// The command line an op runs, or an error (in `why`).
QString commandLine(const QJsonObject& args, QString& why);
// reference_mesh (nothing for other tools).
std::optional<QJsonObject> call(const CallTool& callTool, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::mesh

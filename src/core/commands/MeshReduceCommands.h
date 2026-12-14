// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ReduceMesh, QuadrangulateMesh, RebuildMesh, MeshToNURB, ExtractMeshPart, MeshSplit, MeshTrim, ExtractMeshEdges,
// PolygonCount, CollapseMeshFacesByArea / ByEdgeLength / ByAspectRatio (docs/commands/mesh_reduce_trim.md).

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/MeshReduce.h"

namespace dn {

// ReduceMesh: select meshes, Enter; the window (or the command line's options) sets the target; the viewports show the
// reduced meshes as it changes; OK (Enter) replaces them.
class ReduceMeshCommand : public Command {
public:
    const char* name() const override { return "ReduceMesh"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    static ReduceRequest& remembered();

private:
    Prompt prompt() const;
    Step begin(CommandContext& ctx);
    Step apply(CommandContext& ctx);
    void computePreview(const CommandContext& ctx);
    long faces(const Document& doc) const;
    int targetFor(const ON_Mesh& m) const;

    bool m_options = false;
    std::string m_asking;
    std::vector<ObjectId> m_targets;
    ReduceRequest m_req = remembered();
    long m_total = 0;  // faces of the meshes chosen
    std::vector<PreviewPolyline> m_preview;
};

// The commands that take the selected meshes, maybe a few options, and do their work on Enter.
class MeshToolCommand : public Command {
public:
    enum class Kind { Quadrangulate, Rebuild, ToNurb, ExtractEdges, Count, CollapseArea, CollapseEdge, CollapseAspect };
    explicit MeshToolCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    bool recordsUndo() const override { return m_kind != Kind::Count; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    struct Remembered {
        double angle = 10, ratio = 4;            // QuadrangulateMesh
        MeshEdgeKind edges = MeshEdgeKind::Naked;
        double creaseAngle = 30;                 // ExtractMeshEdges Creases
        double area = 0.01, length = 0.01, aspect = 10;
        bool deleteInput = false;                // MeshToNURB
    };
    static Remembered& remembered();

private:
    Prompt prompt() const;
    std::vector<ObjectId> targets(const Document& doc) const;
    Step run(CommandContext& ctx);
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Kind m_kind;
    Remembered m_values = remembered();
    std::string m_asking;     // a number being asked for
    bool m_confirm = false;   // MeshToNURB: asking whether to go on with a large mesh
};

// ExtractMeshPart: click (or box) faces of meshes; each takes the whole part of its mesh it lies in (the faces that
// hang together across welded edges); Enter takes them out as new meshes.
class ExtractMeshPartCommand : public Command {
public:
    const char* name() const override { return "ExtractMeshPart"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    std::map<ObjectId, std::vector<int>> m_faces;
};

// MeshSplit: the meshes to cut, Enter, then the cutters (meshes, SubD, surfaces, polysurfaces), Enter: each mesh in pieces.
// MeshTrim: the cutters, Enter, then click the parts of meshes to cut away.
class MeshCutCommand : public Command {
public:
    enum class Kind { Split, Trim };
    explicit MeshCutCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::Split ? "MeshSplit" : "MeshTrim"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    std::vector<ON_Mesh> cutterMeshes(const Document& doc, ObjectId except) const;
    Step split(CommandContext& ctx);
    Step trimAt(CommandContext& ctx, ObjectId id, const ON_3dPoint& at, int face);

    Kind m_kind;
    int m_stage = 0;
    std::vector<ObjectId> m_meshes, m_cutters;
    int m_trimmed = 0;
};

}  // namespace dn

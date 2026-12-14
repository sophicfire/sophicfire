// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CollapseMeshEdge, CollapseMeshFace, CollapseMeshVertex, SplitMeshEdge, SwapMeshEdge, WeldEdge, UnweldEdge,
// WeldVertices, UnweldVertex (docs/commands/mesh_edge_edits.md): click mesh edges, faces or vertices (or drag a box over
// them), then Enter; each mesh is changed in place, as one undo step.

#include "core/Command.h"

namespace dn {

class MeshEdgeEditCommand : public Command {
public:
    enum class Kind { CollapseEdge, CollapseFace, CollapseVertex, SplitEdge, SwapEdge, WeldEdge, UnweldEdge, WeldVertices, UnweldVertex };
    explicit MeshEdgeEditCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // WeldVertices' Distance (0: the picked vertices become one); kept while the program runs.
    static double& rememberedDistance();

private:
    struct EdgePick {
        ObjectId id;
        ON_3dPoint a, b;
    };
    struct VertexPick {
        ObjectId id;
        ON_3dPoint p;
    };
    struct FacePick {
        ObjectId id;
        std::vector<ON_3dPoint> corners;
    };
    bool wantsEdges() const;
    bool wantsFaces() const { return m_kind == Kind::CollapseFace; }
    bool wantsVertices() const { return !wantsEdges() && !wantsFaces(); }
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    void take(const Document& doc, ObjectId id, int part, bool toggle);
    Step run(CommandContext& ctx);
    Step split(CommandContext& ctx, const ON_3dPoint& at);

    Kind m_kind;
    std::vector<EdgePick> m_edges;
    std::vector<VertexPick> m_vertices;
    std::vector<FacePick> m_faces;
    bool m_askDistance = false;
    bool m_onEdge = false;  // SplitMeshEdge: the edge is chosen, now the point on it
};

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveEdge: edges of a solid made of flat faces moved (docs/commands/move_edge.md).

#include <vector>

#include "core/Command.h"

namespace dn {

// MoveUntrimmedEdge (docs/commands/move_untrimmed_edge.md) is the same command under its own name: our MoveEdge already
// carries the edge's corners and pulls the faces beside it along.
class MoveEdgeCommand : public Command {
public:
    explicit MoveEdgeCommand(bool untrimmed = false) : m_untrimmed(untrimmed) {}
    const char* name() const override { return m_untrimmed ? "MoveUntrimmedEdge" : "MoveEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Edges, Base, Target };
    Prompt prompt() const;
    Step finish(CommandContext& ctx, const ON_3dVector& move);
    bool m_untrimmed = false;
    Stage m_stage = Stage::Edges;
    ObjectId m_object = 0;
    std::vector<int> m_edges;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    // The user, 2026-12-03 ("用这个move edge 命令 ... 也没有操作轴"): once the edges are picked, arrows at the last edge's
    // middle, as a gumball's: out of the solid between its faces, and into each of its two faces. A drag on one moves
    // the edges along it (released: done); two points still work.
    struct Arrow {
        ON_3dPoint base;
        ON_3dVector dir;
    };
    std::vector<Arrow> m_arrows;
    double m_arrowLength = 1;
    int m_dragArrow = -1;
    double m_grabAlong = 0, m_dragged = 0;
    void makeArrows(const CommandContext& ctx);
};

// MoveUntrimmedFace: faces of a flat-faced solid moved with their corners (docs/commands/move_untrimmed_face.md).
class MoveUntrimmedFaceCommand : public Command {
public:
    const char* name() const override { return "MoveUntrimmedFace"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Faces, Base, Target };
    Prompt prompt() const;
    Step finish(CommandContext& ctx, const ON_3dVector& move);
    Stage m_stage = Stage::Faces;
    ObjectId m_object = 0;
    std::vector<int> m_faces;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
};

}  // namespace dn

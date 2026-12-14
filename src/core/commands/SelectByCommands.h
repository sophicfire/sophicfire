// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Selecting by kind and by property (docs/commands/select_by_type.md): SelPt, SelCrv, SelSrf, SelPolysrf, SelMesh,
// SelText, SelDim, SelHatch, SelDot; SelDup, SelDupAll; SelColor, SelLayer. Each adds to the selection; none is an undo
// step.

#include <optional>

#include "core/Command.h"

namespace dn {

class SelectByKindCommand : public Command {
public:
    enum class Kind { Point, Curve, Surface, Polysurface, Mesh, Text, Dimension, Hatch, Dot, PointCloud };
    explicit SelectByKindCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
};

// By shape state (docs/commands/select_by_state.md): closed / open, planar, short curves; closed / open, planar,
// trimmed / untrimmed single surfaces; closed / open polysurfaces; closed / open meshes. Each adds to the selection.
// SelShortCrv first asks the length (a number, or two points), remembered for next time.
class SelectByStateCommand : public Command {
public:
    enum class State {
        ClosedCrv, OpenCrv, PlanarCrv, ShortCrv,
        ClosedSrf, OpenSrf, PlanarSrf, TrimmedSrf, UntrimmedSrf,
        ClosedPolysrf, OpenPolysrf, ClosedMesh, OpenMesh,
        Bad,  // SelBadObjects (docs/commands/check.md): objects that are not valid
        Solid  // card 58F: SelSolid, every closed surface and polysurface (a solid), whatever its faces
    };
    explicit SelectByStateCommand(State s) : m_state(s) {}
    const char* name() const override;
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step selectShorter(CommandContext& ctx, double length);
    State m_state;
    std::optional<ON_3dPoint> m_first;  // SelShortCrv: the first of two points measuring the length
};

// SelDup (all = false): of each set of objects lying exactly on each other, all but the first; SelDupAll: all of them.
class SelDupCommand : public Command {
public:
    explicit SelDupCommand(bool all) : m_all(all) {}
    const char* name() const override { return m_all ? "SelDupAll" : "SelDup"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    bool m_all;
};

// SelColor / SelLayer: objects with the colour / on the layer of the object picked (or selected first); SelLayer also
// takes a layer's name.
class SelectSameCommand : public Command {
public:
    explicit SelectSameCommand(bool layer) : m_layer(layer) {}
    const char* name() const override { return m_layer ? "SelLayer" : "SelColor"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step selectLike(CommandContext& ctx, ObjectId reference);
    Step selectLayer(CommandContext& ctx, int layer);
    bool m_layer;
};

// SelLast, SelPrev, SelName (docs/commands/select_last_prev_name.md): the selection replaced by the last command's
// result, the previous selection, or the objects with a name matching what is typed (* and ? wildcards, any case).
class SelectRecallCommand : public Command {
public:
    enum class Kind { Last, Previous, Name };
    explicit SelectRecallCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::Last ? "SelLast" : m_kind == Kind::Previous ? "SelPrev" : "SelName"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step selectOnly(CommandContext& ctx, const std::vector<ObjectId>& ids, const char* none);
    Kind m_kind;
};

// Whether `name` matches `pattern` (* any run of characters, ? one; letters in any case).
bool nameMatches(const std::string& pattern, const std::string& name);

}  // namespace dn

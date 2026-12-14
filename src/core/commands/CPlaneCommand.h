// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CPlane: moves and turns the active viewport's construction plane; CPlaneTop and the like; UndoCPlaneChange,
// RedoCPlaneChange. See docs/commands/cplane.md. None of them changes the model, so none is an undo step.

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

// The plane through `origin` with normal `z`, its x as near `towardsX` as can be (another direction when that is
// along z).
ON_Plane planeFacing(const ON_3dPoint& origin, ON_3dVector z, const ON_3dVector& towardsX);
// The construction plane a CPlane option makes from what was given (each null when the input does not serve).
ON_Plane cplaneThreePoints(const ON_3dPoint& o, const ON_3dPoint& x, const ON_3dPoint& onPlane);
ON_Plane cplaneXAxis(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& x);
ON_Plane cplaneZAxis(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& z);
ON_Plane cplaneVertical(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& x);
ON_Plane cplaneRotated(const ON_Plane& now, int axis, double degrees);
// On an object: a planar curve's plane, or the planar face of a surface or polysurface nearest `at`.
ON_Plane cplaneOnObject(const ON_Plane& now, const ON_Geometry& g, const ON_3dPoint& at, double tol);
// On a surface's face at a point: the normal there as z, x along the surface's u.
ON_Plane cplaneOnSurface(const ON_Brep& b, int face, const ON_3dPoint& at);
// Across a curve at a point: z along it, x towards its bend (or kept near the old x where it is straight).
ON_Plane cplaneAcrossCurve(const ON_Plane& now, const ON_Curve& c, const ON_3dPoint& at);
// A world plane by name: Top, Bottom, Front, Back, Right, Left.
ON_Plane worldCPlane(const std::string& name);

class CPlaneCommand : public Command {
public:
    const char* name() const override { return "CPlane"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Mode { Origin, World, ThreePoint, XAxis, ZAxis, Elevation, Rotate, Object, Surface, Curve, Vertical };
    Prompt prompt(const CommandContext& ctx) const;
    Step choose(CommandContext& ctx, const std::string& option);
    Step set(CommandContext& ctx, const ON_Plane& plane, const std::string& what);

    Mode m_mode = Mode::Origin;
    std::vector<ON_3dPoint> m_points;
    int m_axis = 2;  // Rotate: 0 x, 1 y, 2 z
};

// CPlaneTop, CPlaneFront and the rest: the world plane at once.
class WorldCPlaneCommand : public Command {
public:
    explicit WorldCPlaneCommand(std::string which) : m_which(std::move(which)), m_name("CPlane" + m_which) {}
    const char* name() const override { return m_name.c_str(); }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    std::string m_which, m_name;
};

// NamedCPlane: Save the active viewport's construction plane by name; Restore (or Select) one saved; Delete one; Import
// those of another 3dm file (docs/commands/named_views.md; one of the same name is replaced). Kept in the document and
// its file.
class NamedCPlaneCommand : public Command {
public:
    const char* name() const override { return "NamedCPlane"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Mode { Choose, Save, Restore, Delete, Import };
    Step import(CommandContext& ctx, const std::string& path);
    Prompt prompt(const CommandContext& ctx) const;
    Step choose(CommandContext& ctx, const std::string& option);
    std::string defaultName(const CommandContext& ctx) const;
    Mode m_mode = Mode::Choose;
};

// UndoCPlaneChange (-1) and RedoCPlaneChange (+1).
class StepCPlaneCommand : public Command {
public:
    explicit StepCPlaneCommand(int step) : m_step(step) {}
    const char* name() const override { return m_step < 0 ? "UndoCPlaneChange" : "RedoCPlaneChange"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    int m_step;
};

}  // namespace dn

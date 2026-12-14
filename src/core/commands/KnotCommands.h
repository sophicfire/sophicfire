// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// InsertKnot, RemoveKnot and ChangeDegree (docs/commands/knots_degree.md).

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"

class ON_NurbsSurface;
class ON_NurbsCurve;

namespace dn {

class KnotEditCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

protected:
    virtual bool adding() const = 0;

private:
    Prompt prompt() const;
    Step take(CommandContext& ctx, ObjectId id);
    Step pick(CommandContext& ctx, const ON_3dPoint& at);
    Step automatic(CommandContext& ctx);
    Step removeGroups(CommandContext& ctx, const std::vector<int>& groups);
    void refreshGroups(const CommandContext& ctx);
    ObjectId m_object = 0;
    bool m_isCurve = false, m_changed = false;
    int m_direction = 0;  // 0 U, 1 V, 2 both (adding only)
    // What a box can take when removing: each knot's point, or points along each knot line; and the knot of each.
    std::vector<std::vector<ON_3dPoint>> m_groups;
    std::vector<double> m_groupKnots;
};

class InsertKnotCommand : public KnotEditCommand {
public:
    const char* name() const override { return "InsertKnot"; }

protected:
    bool adding() const override { return true; }
};

class RemoveKnotCommand : public KnotEditCommand {
public:
    const char* name() const override { return "RemoveKnot"; }

protected:
    bool adding() const override { return false; }
};

class ChangeDegreeCommand : public Command {
public:
    const char* name() const override { return "ChangeDegree"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Settings, Value };
    enum class Field { Degree, UDegree, VDegree };
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids);
    std::string recompute(const CommandContext& ctx);
    int& field(Field f);

    Stage m_stage = Stage::Select;
    Field m_field = Field::Degree;
    std::vector<ObjectId> m_curves, m_surfaces;
    int m_degree = 3, m_uDegree = 3, m_vDegree = 3;
    std::vector<std::pair<ObjectId, std::unique_ptr<ON_Geometry>>> m_results;
    std::string m_problem;
};

}  // namespace dn

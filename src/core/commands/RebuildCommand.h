// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Rebuild (docs/commands/rebuild.md): refit curves and surfaces with a chosen point count and degree.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class RebuildCommand : public Command {
public:
    const char* name() const override { return "Rebuild"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Settings, Value, Master };
    // The settings that take a number (asked for on their own line).
    enum class Field { PointCount, Degree, UPointCount, VPointCount, UDegree, VDegree };
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids);
    // Rebuilds every chosen object with the current settings (kept for the preview and for Enter);
    // returns the line for the command history.
    std::string recompute(const CommandContext& ctx);
    Step finish(CommandContext& ctx);
    int& field(Field f);

    Stage m_stage = Stage::Select;
    Field m_field = Field::PointCount;
    std::vector<ObjectId> m_curves, m_surfaces;
    int m_points = 10, m_degree = 3;                        // curves
    int m_uPoints = 10, m_vPoints = 10, m_uDegree = 3, m_vDegree = 3;  // surfaces
    bool m_deleteInput = true, m_keepTangents = false;
    std::vector<std::pair<ObjectId, std::unique_ptr<ON_Geometry>>> m_results;
    double m_deviation = 0;
    std::string m_problem;  // why the current settings give no result
    // SelectMasterCurve (card B-A, docs/commands/buttons_finish.md): the curves take a picked curve's point count and
    // degree; the master itself is left as it is. `m_askMaster`: asked for as soon as the curves are taken (the button).
    bool m_askMaster = false;
    Step pickMaster(CommandContext& ctx, const Input& in);
};

}  // namespace dn

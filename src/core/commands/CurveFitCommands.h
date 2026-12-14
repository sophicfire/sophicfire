// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FitCrv and Fair (docs/commands/fit_fair.md): select curves, see the result, Enter.

#include <memory>
#include <vector>

#include "core/Command.h"

namespace dn {

class CurveFitCommand : public Command {
public:
    explicit CurveFitCommand(bool fair);
    const char* name() const override { return m_fair ? "Fair" : "FitCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Confirm, Number };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);

    bool m_fair = false;
    Stage m_stage = Stage::Select;
    int m_asking = 0;  // 1 Tolerance, 2 Degree
    std::vector<ObjectId> m_curves;
    std::vector<ObjectId> m_done;                         // the curves with a result
    std::vector<std::shared_ptr<const ON_Curve>> m_results;
    double m_tol = 0;  // 0: not set yet (FitCrv: the document's tolerance)
    int m_degree = 3;
    int m_keep = 1;    // Fair: 0 Position, 1 Tangency, 2 Curvature
    bool m_delete = true;
};

}  // namespace dn

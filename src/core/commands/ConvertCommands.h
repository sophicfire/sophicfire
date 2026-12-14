// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Convert, ConvertToArcs and SimplifyCrv (docs/commands/crv_convert.md).

#include <memory>
#include <vector>

#include "core/Command.h"
#include "core/CurveConvert.h"

namespace dn {

// `arcs`: the Convert to arcs button (Output=Arcs for this run).
class ConvertCommand : public Command {
public:
    explicit ConvertCommand(bool arcs = false);
    const char* name() const override { return m_toArcs ? "ConvertToArcs" : "Convert"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Confirm, Number };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);

    bool m_toArcs = false;
    bool m_outputForRun = false;  // the output was given by how it was started (a button, a menu item)
    Stage m_stage = Stage::Select;
    int m_asking = 0;  // 1 Tolerance, 2 AngleTolerance, 3 MinLength, 4 MaxLength
    std::vector<ObjectId> m_curves;
    ConvertOptions m_o;
    bool m_delete = true;
    std::vector<std::unique_ptr<ON_Curve>> m_results;
};

class SimplifyCrvCommand : public Command {
public:
    const char* name() const override { return "SimplifyCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn

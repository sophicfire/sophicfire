// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurveBoolean (right click: CurveBooleanDeleteinputs): click the regions planar curves enclose; their outlines are
// made. See docs/commands/curve_boolean.md.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/CurveBoolean.h"

namespace dn {

class CurveBooleanCommand : public Command {
public:
    explicit CurveBooleanCommand(bool deleteInput) : m_deleteInput(deleteInput), m_name(deleteInput ? "CurveBooleanDeleteinputs" : "CurveBoolean") {}
    const char* name() const override { return m_name; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    Step choose(CommandContext& ctx);  // the curves are chosen: find the regions
    Step make(CommandContext& ctx);

    bool m_deleteInput = false;
    bool m_combine = true;
    const char* m_name;
    bool m_picking = false;
    std::vector<ObjectId> m_curves;
    std::unique_ptr<CurveRegions> m_regions;
    std::vector<int> m_picked;
};

}  // namespace dn

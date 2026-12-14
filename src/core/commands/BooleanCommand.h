// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BooleanUnion, BooleanDifference and BooleanIntersection of closed solids. See docs/commands/boolean.md
// (step three).

#include <memory>
#include <vector>

#include "core/Boolean.h"
#include "core/Command.h"

namespace dn {

class BooleanCommand : public Command {
public:
    explicit BooleanCommand(BooleanOp op) : m_op(op) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    BooleanOp m_op;
    bool m_second = false;           // selecting the second set (Difference, Intersection)
    std::vector<ObjectId> m_first;   // the first set, once chosen
    bool m_deleteInput = true;       // batch 34B: DeleteInput=No keeps the solids used
    // Card 34D (docs/commands/ai_freeform.md): Fillet=r rounds the seams the Boolean makes (where the solids met) before
    // it ends; FilletType=Fillet|Chamfer|Blend. Union and Difference only; not remembered (each run starts at 0).
    double m_fillet = 0;
    int m_filletType = 1;  // EdgeFinish: 1 Fillet, 2 Chamfer, 3 Blend
};

// BooleanSplit: solids divided by other solids or by surfaces into closed solids. See
// docs/commands/boolean_split.md.
class BooleanSplitCommand : public Command {
public:
    const char* name() const override { return "BooleanSplit"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx, const std::vector<ObjectId>& cutters);
    bool m_second = false;
    std::vector<ObjectId> m_first;
};

// Boolean2Objects: two solids, the results shown one after another until one is taken. See
// docs/commands/boolean2_objects.md.
class Boolean2ObjectsCommand : public Command {
public:
    const char* name() const override { return "Boolean2Objects"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& two);
    Step finish(CommandContext& ctx);
    void next();  // the next result that could be made
    ObjectId m_a = 0, m_b = 0;
    bool m_choosing = false;
    bool m_deleteInput = true;
    Boolean2Result m_kind = Boolean2Result::Union;
    std::vector<std::shared_ptr<BooleanResult>> m_results;  // per kind
};

}  // namespace dn

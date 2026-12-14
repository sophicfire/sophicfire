// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Join, JoinCopy and Explode. See docs/commands/join_explode.md.

#include "core/Command.h"

namespace dn {

class JoinExplodeCommand : public Command {
public:
    enum class Kind { Join, JoinCopy, Explode };
    explicit JoinExplodeCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    // Each adds what it makes to `made` and returns its part of the message.
    std::string join(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made);
    std::string joinSurfaces(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made);
    std::string explode(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made);
    std::string explodeSurfaces(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made);

    Kind m_kind;
    std::vector<ObjectId> m_ungrouped;  // Explode: objects with nothing to split, taken out of their group
};

// Card 58F: ExplodeBlock. The selected block instances replaced by their members all the way down: nested instances are
// exploded too, until only plain objects are left (Explode goes one level).
class ExplodeBlockCommand : public Command {
public:
    const char* name() const override { return "ExplodeBlock"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn

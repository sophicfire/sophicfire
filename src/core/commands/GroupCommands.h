// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Group, Ungroup, UngroupAll, AddToGroup, RemoveFromGroup, SetGroupName, SelGroup
// (docs/commands/group.md).

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

// The commands that work on selected objects: select (or use what is already selected), then Enter.
class GroupCommandBase : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

protected:
    virtual const char* selectText() const = 0;
    // The selected objects are known; do the work (or ask more) and say what happened.
    virtual Step withObjects(CommandContext& ctx) = 0;
    // Input after withObjects asked for more.
    virtual Step more(CommandContext& ctx, const Input& in);
    Prompt selectPrompt() const;

    std::vector<ObjectId> m_objects;
    bool m_selecting = true;
};

class GroupCommand : public GroupCommandBase {
public:
    const char* name() const override { return "Group"; }

protected:
    const char* selectText() const override { return "Select objects to group. Press Enter when done"; }
    Step withObjects(CommandContext& ctx) override;
    Step more(CommandContext& ctx, const Input& in) override;

private:
    std::string m_default;
};

class UngroupCommand : public GroupCommandBase {
public:
    explicit UngroupCommand(bool all) : m_all(all) {}
    const char* name() const override { return m_all ? "UngroupAll" : "Ungroup"; }

protected:
    const char* selectText() const override { return "Select groups to ungroup. Press Enter when done"; }
    Step withObjects(CommandContext& ctx) override;

private:
    bool m_all;
};

class AddToGroupCommand : public GroupCommandBase {
public:
    const char* name() const override { return "AddToGroup"; }

protected:
    const char* selectText() const override { return "Select objects to add to a group. Press Enter when done"; }
    Step withObjects(CommandContext& ctx) override;
    Step more(CommandContext& ctx, const Input& in) override;
};

class RemoveFromGroupCommand : public GroupCommandBase {
public:
    const char* name() const override { return "RemoveFromGroup"; }

protected:
    const char* selectText() const override
    {
        return "Select objects to take out of their groups (Cmd+Shift picks one alone). Press Enter when done";
    }
    Step withObjects(CommandContext& ctx) override;
};

class SetGroupNameCommand : public GroupCommandBase {
public:
    const char* name() const override { return "SetGroupName"; }

protected:
    const char* selectText() const override { return "Select a group to name. Press Enter when done"; }
    Step withObjects(CommandContext& ctx) override;
    Step more(CommandContext& ctx, const Input& in) override;

private:
    int m_group = 0;
    std::string m_current;
};

class SelGroupCommand : public Command {
public:
    const char* name() const override { return "SelGroup"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
};

}  // namespace dn

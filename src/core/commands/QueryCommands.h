// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What, List, PointsFromUV, EvaluatePt, EvaluateUVPt, Domain (docs/commands/query.md): an object described, a point's coordinates, a
// surface point's (u, v), a curve's or surface's parameter range. None changes the document.

#include "core/Command.h"

namespace dn {

class WhatCommand : public Command {
public:
    const char* name() const override { return "What"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step describe(CommandContext& ctx);
};

class ListCommand : public Command {
public:
    const char* name() const override { return "List"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step list(CommandContext& ctx);
};

// PointsFromUV (docs/commands/list_points_from_uv.md): points put on a face at typed (u, v), until Enter.
class PointsFromUVCommand : public Command {
public:
    const char* name() const override { return "PointsFromUV"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    ObjectId m_object = 0;
    int m_face = -1;
    int m_added = 0;
};

class EvaluatePtCommand : public Command {
public:
    const char* name() const override { return "EvaluatePt"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
};

class EvaluateUVPtCommand : public Command {
public:
    const char* name() const override { return "EvaluateUVPt"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
};

class DomainCommand : public Command {
public:
    const char* name() const override { return "Domain"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
};

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractPt, CrvStart, CrvEnd, ClosestPt (docs/commands/points_from_objects.md): point objects at control points,
// curve ends, and the places of objects nearest a base point. New points go on the current layer and are selected.

#include "core/Command.h"

namespace dn {

// ExtractPt: selected control points (with PointsOn) if there are any; otherwise every control point of the selected
// objects (mesh vertices, point cloud points).
class ExtractPtCommand : public Command {
public:
    const char* name() const override { return "ExtractPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

// CrvStart / CrvEnd: a point where each selected curve starts / ends.
class CrvEndPtCommand : public Command {
public:
    explicit CrvEndPtCommand(bool end) : m_end(end) {}
    const char* name() const override { return m_end ? "CrvEnd" : "CrvStart"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
    bool m_end;
};

// ClosestPt: pick objects, then a base point (options CreatePoint, CreateLine): a point on each object nearest it,
// and a line from the base point to it when CreateLine=Yes. Option Object (or args "Object", the toolbar button's
// left click; docs/commands/closest_pt_object.md): pick another object instead, and get the nearest pair of points
// between it and each picked object (a line between them when CreateLine=Yes).
class ClosestPtCommand : public Command {
public:
    ClosestPtCommand();
    const char* name() const override { return "ClosestPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The options the next run starts from (kept while the program runs; saved when a run finishes; tests reset them).
    static bool& rememberedCreatePoint();
    static bool& rememberedCreateLine();

private:
    Prompt basePrompt() const;
    Prompt referencePrompt() const;
    Step askReference(CommandContext& ctx);
    Step run(CommandContext& ctx, const ON_3dPoint& base);
    Step runObject(CommandContext& ctx, ObjectId reference);
    bool m_asking = false;  // asking for the base point (or, in Object mode, the other object)
    bool m_objectMode = false;
    std::vector<ObjectId> m_objects;
    bool m_createPoint, m_createLine;
};

}  // namespace dn

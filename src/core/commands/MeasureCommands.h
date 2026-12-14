// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Length, Distance, Angle, Area, Volume (docs/commands/measure.md). They report on the command line
// and change nothing in the model.

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

// Length: curves and surface edges, clicked or boxed (again to drop one); Enter reports.
class LengthCommand : public Command {
public:
    const char* name() const override { return "Length"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Step report(CommandContext& ctx) const;
    std::vector<ObjectId> m_curves;
    std::vector<std::pair<ObjectId, int>> m_edges;
};

class DistanceCommand : public Command {
public:
    const char* name() const override { return "Distance"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    std::optional<ON_3dPoint> m_first;
};

// Angle: the two ends of one line, then the two ends of another.
class AngleCommand : public Command {
public:
    const char* name() const override { return "Angle"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    std::vector<ON_3dPoint> m_points;
};

// Area (volume == false) and Volume (volume == true) of the chosen objects.
class MassCommand : public Command {
public:
    explicit MassCommand(bool volume) : m_volume(volume) {}
    const char* name() const override { return m_volume ? "Volume" : "Area"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step report(CommandContext& ctx) const;
    bool m_volume = false;
};

// AreaCentroid, VolumeCentroid (a point at each centroid) and AreaMoments, VolumeMoments (the figures in a text window)
// (docs/commands/centroids_moments.md).
class MassPropertiesCommand : public Command {
public:
    MassPropertiesCommand(bool volume, bool moments) : m_volume(volume), m_moments(moments) {}
    const char* name() const override
    {
        return m_volume ? (m_moments ? "VolumeMoments" : "VolumeCentroid") : (m_moments ? "AreaMoments" : "AreaCentroid");
    }
    bool recordsUndo() const override { return !m_moments; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step report(CommandContext& ctx) const;
    bool m_volume = false, m_moments = false;
};

}  // namespace dn

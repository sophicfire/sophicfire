// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtrudeCrvToPoint / Tapered / AlongCrv and ExtrudeSrfToPoint / Tapered / AlongCrv
// (docs/commands/extrude_variants.md): one command class, told which kind and whether it takes surfaces.

#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class ExtrudeVariantCommand : public Command {
public:
    enum class Kind { ToPoint, Tapered, AlongCrv };
    ExtrudeVariantCommand(Kind kind, bool surfaces);
    const char* name() const override { return m_name.c_str(); }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Point, Distance, Angle, DirFrom, DirTo, Path, SubStart, SubEnd };
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids);
    // The results for a point (ToPoint), a distance (Tapered) or a path (AlongCrv), each with its source.
    std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> results(const CommandContext& ctx, const ON_3dPoint& apex,
                                                                      double distance, const ON_Curve* path,
                                                                      std::string* why) const;
    Step make(CommandContext& ctx, const ON_3dPoint& apex, double distance, const ON_Curve* path);
    double distanceTo(const ON_3dPoint& p) const { return (p - m_base) * m_dir; }
    // SubCurve: the part of the path from m_subFrom to the point of it nearest `to`, running that way (a closed path:
    // the shorter way round). Null when there is none.
    std::unique_ptr<ON_Curve> subPath(const CommandContext& ctx, const ON_3dPoint& to) const;

    Kind m_kind;
    bool m_surfaces;
    std::string m_name;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_sources;
    ON_3dVector m_dir = ON_3dVector::ZAxis;
    ON_3dPoint m_base;
    ON_3dPoint m_dirFrom;
    bool m_bothSides = false;
    bool m_solid = false;      // this run's choice; kept for the next run when the command finishes
    double m_angle = 5;        // degrees, this run's
    // SubCurve (docs/commands/toolbar_variants_2.md): only along the part of the path between two points picked on it.
    // Set by the button's argument or the option; not kept between runs.
    bool m_subCurve = false;
    ObjectId m_path = 0;
    ON_3dPoint m_subFrom;
};

}  // namespace dn

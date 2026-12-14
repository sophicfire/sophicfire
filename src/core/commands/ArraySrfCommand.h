// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ArraySrf and ArrayCrvOnSrf (docs/commands/array_srf.md): copies standing on a surface, in a grid over its
// parameters or along a curve lying on it.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Deform.h"

namespace dn {

class ArraySrfCommand : public Command {
public:
    enum class Kind { Grid, Curve };
    explicit ArraySrfCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::Grid ? "ArraySrf" : "ArrayCrvOnSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Base, Up, Path, Surface, CountU, CountV, Confirm, Value };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    // Where the copies go; `why` says what is wrong when none can.
    std::vector<SurfaceSpot> spots(const CommandContext& ctx, std::string* why = nullptr) const;
    const ON_BrepFace* face(const CommandContext& ctx) const;
    Step make(CommandContext& ctx);

    Kind m_kind;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
    ON_Plane m_plane;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    ON_3dVector m_up = ON_3dVector::ZAxis;
    std::shared_ptr<ON_Curve> m_path;  // ArrayCrvOnSrf
    bool m_fromEnd = false;
    ObjectId m_surface = 0;
    int m_face = 0;
    int m_nu = 4, m_nv = 3;  // ArraySrf
    int m_count = 5;         // ArrayCrvOnSrf
    double m_distance = 0;   // ArrayCrvOnSrf: > 0 to space by distance instead
    std::string m_pending;
};

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Rotate, Rotate3D, Scale, Scale2D and Mirror share one flow: select objects, give a few points
// (or a number), preview, apply. See docs/commands/rotate_scale_mirror.md.

#include <memory>
#include <optional>

#include "core/Command.h"

namespace dn {

class TransformCommand : public Command {
public:
    enum class Kind { Rotate, Rotate3D, Scale, Scale2D, Scale1D, Mirror, Shear };
    explicit TransformCommand(Kind k);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Select: objects. Base: centre / origin / axis start / mirror start. Axis: axis end (Rotate3D)
    // or mirror end (Mirror). Value: angle or factor, or the first reference point. Ref: second reference point.
    // Direction: Scale1D, after a typed factor: which way to scale.
    enum class Stage { Select, Base, Axis, Value, Ref, Direction };
    Prompt prompt() const;
    Stage afterBase() const;
    // The transform for a given final input; nullopt if it would be degenerate.
    std::optional<ON_Xform> transformForNumber(const CommandContext& ctx, double value) const;
    std::optional<ON_Xform> transformForPoint(const CommandContext& ctx, const ON_3dPoint& p) const;
    ON_3dVector axis(const CommandContext& ctx) const;  // rotation axis direction (unit)
    Step apply(CommandContext& ctx, const ON_Xform& xf);
    // With Copy=Yes, Rotate, Rotate3D, Scale and Scale2D keep making copies until Enter or Esc.
    bool repeats() const { return m_copy && m_kind != Kind::Mirror; }
    Step finish(CommandContext& ctx);

    Kind m_kind;
    Stage m_stage = Stage::Select;
    bool m_copy;
    std::vector<ObjectId> m_objects;
    std::vector<ObjectId> m_copies;  // copies made so far by a repeating Copy
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    ON_3dPoint m_axisEnd = ON_3dPoint::UnsetPoint;
    ON_3dPoint m_ref1 = ON_3dPoint::UnsetPoint;
    double m_factor = 1;  // Scale1D's typed factor, until the direction is given
    ON_Plane m_plane;  // construction plane when the command started
    // Mirror 3Point (batch 19, docs/commands/rotate_scale_mirror.md 第 15 节): the mirror plane through three points
    // (base, m_axisEnd, then the third), not through a line and the construction plane's normal.
    bool m_threePoint = false;
    std::optional<ON_Xform> mirrorThrough(const ON_3dPoint& c) const;
    // Card 39J2 (docs/commands/batch39_plan.md): Scale, Scale2D and Scale1D with Individual=Yes scale each part about its
    // own centre: each picked SubD region (control points joined by edges), each group of a mesh's picked vertices, each
    // other object's picked points, each whole object; the factor and direction (plane) as given, one undo step.
    bool m_individual = false;
    bool scales() const { return m_kind == Kind::Scale || m_kind == Kind::Scale2D || m_kind == Kind::Scale1D; }
    std::unique_ptr<ON_Geometry> target(const Document& doc, ObjectId id, const ON_Xform& xf) const;
};

// Applies `xf` to these objects (or to their selected control points): replaced, or with `copy` copied, the copies added
// to `copies`. Says what could not be done ("" if all went well).
std::string applyTransform(Document& doc, const std::vector<ObjectId>& objects, const ON_Xform& xf, bool copy, std::vector<ObjectId>& copies);

// Card 39J2: the parts Individual=Yes scales one by one: for each object its picked control points in groups joined by
// edges (a SubD's net, a mesh's faces; other kinds: all its picked points one group), or the whole object; each with the
// centre of its box.
struct TransformPart {
    ObjectId id = 0;
    std::vector<int> points;  // empty: the whole object
    ON_3dPoint centre;
};
std::vector<TransformPart> individualParts(const Document& doc, const std::vector<ObjectId>& objects);
// `xf` (made about `base`) made about `centre` instead: T(centre - base) * xf * T(base - centre).
ON_Xform aboutCentre(const ON_Xform& xf, const ON_3dPoint& base, const ON_3dPoint& centre);
// Object `id` with each of its parts transformed about its own centre; null when that cannot be done.
std::unique_ptr<ON_Geometry> individuallyTransformed(const Document& doc, ObjectId id, const std::vector<TransformPart>& parts,
                                                     const ON_Xform& xf, const ON_3dPoint& base);

}  // namespace dn

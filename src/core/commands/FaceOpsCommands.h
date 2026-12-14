// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetFace, DraftFace and Thicken (batch 25, docs/commands/offset_draft_thicken.md): faces of a solid offset or drafted,
// an open surface or polysurface thickened into a solid. One command class, three kinds. The result previews as soon as
// there is something to work on, with an arrow to drag for the distance, angle or thickness (as FilletEdge's, batch 16);
// the geometry is OCCT's (core/FaceOps.h), computed on another thread while the arrow is dragged.

#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class FaceOpCommand : public Command {
public:
    enum class Kind { Offset, Draft, Thicken };
    explicit FaceOpCommand(Kind k) : m_kind(k) {}
    ~FaceOpCommand() override;
    const char* name() const override
    {
        return m_kind == Kind::Offset ? "OffsetFace" : m_kind == Kind::Draft ? "DraftFace" : "Thicken";
    }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    bool poll(std::string& message) override;

    // The preview computed on another thread (the window turns it on); off: at once (tests).
    static void setBackground(bool on);

    // One computation (runs on any thread).
    struct Request {
        Kind kind = Kind::Offset;
        std::shared_ptr<const ON_Brep> brep;
        std::vector<int> faces;
        double value = 1;  // distance, angle (degrees) or thickness
        int side = 1;      // Thicken: 1 along the normals, -1 against, 0 both
        ON_3dVector pull = ON_3dVector::ZAxis;
        ON_Plane neutral = ON_xy_plane;
        double tol = 0.001;
    };
    struct Outcome {
        std::shared_ptr<const ON_Brep> result;  // null: could not be made
        std::string why;
        double ms = 0;
        double value = 0;
    };
    static Outcome compute(const Request& r);

private:
    enum class Stage { Pick, Neutral, Value };
    Prompt prompt() const;
    const ON_Brep* brep(const CommandContext& ctx) const;
    void toggleFace(int face);
    void updateHandle(const CommandContext& ctx);
    std::string refresh(CommandContext& ctx, bool say);
    void adopt(Outcome o) const;
    void wait() const;
    Step apply(CommandContext& ctx);
    Step toValue(CommandContext& ctx);
    double& value() const;
    std::string valueText(double v) const;
    double handleLength(double v) const;  // the arrow's length for a value
    double valueAt(double along) const;   // the value for a point along the arrow's line (from grab)
    bool live() const { return m_stage == Stage::Value || (m_kind == Kind::Offset && !m_faces.empty()); }

    // Batch 30C (docs/commands/ai_native_schema.md, decision 4): Thicken given a SubD hands it to OffsetSubD Solid=Yes,
    // which runs in its place (the answers say so); every input then goes to it.
    std::unique_ptr<Command> m_subd;
    bool m_subdSolidWas = false;
    Step toSubD(CommandContext& ctx);
    Step fromSubD(Step s, const std::string& first = {}) const;
    Step subdInput(CommandContext& ctx, const Input& in);

    Kind m_kind;
    Stage m_stage = Stage::Pick;
    ObjectId m_object = 0;
    std::vector<int> m_faces;
    int m_neutralFace = -1;
    ON_Plane m_neutral = ON_xy_plane;
    ON_3dVector m_pull = ON_3dVector::ZAxis;
    bool m_asking = false;  // the option's value is typed next
    // The arrow: from `base` along `dir` (unit); `h` (DraftFace) the first face's middle's height over the neutral plane.
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    ON_3dVector m_dir = ON_3dVector::ZeroVector;
    double m_h = 0;
    bool m_dragging = false;
    double m_grabAlong = 0, m_grabValue = 0;
    // The last result that could be made, and the latest asked for.
    mutable std::shared_ptr<const ON_Brep> m_result;
    mutable bool m_bad = false, m_haveOutcome = false;
    mutable std::string m_lastWhy;
    mutable double m_lastMs = 0;
    mutable std::optional<std::future<Outcome>> m_running;
    mutable std::optional<Request> m_pending;
    mutable bool m_sayWhenDone = false;
};

}  // namespace dn

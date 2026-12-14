// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD commands (docs/commands/subd_basics.md): SubDBox, SubDPlane, SubDSphere, SubDCylinder, SubDCone,
// SubDTruncatedCone, SubDTorus, SubDEllipsoid (the NURBS primitive's own command takes the points, this adds the face
// counts and makes a SubD), ToSubD, ToNURBS, SubDDisplayToggle and SelSubD.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/SubD.h"

namespace dn {

class SubDPrimitiveCommand : public Command {
public:
    using Kind = PrimitiveShape::Kind;
    explicit SubDPrimitiveCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override { return m_inner->preview(ctx, cursor); }
    std::vector<PreviewPolyline> snapTargets() const override { return m_inner->snapTargets(); }
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const override { return m_inner->snapCurves(); }

    // The counts the next run starts from (kept while the program runs; tests reset them).
    static SubDFaceCounts& remembered(Kind kind);

private:
    std::vector<std::string> optionNames() const;
    std::string valueOf(const std::string& option) const;
    Step after(Step s);
    Prompt decorated(Prompt p) const;
    Prompt valuePrompt() const;
    bool set(const std::string& option, const std::string& value, std::string& why);
    bool make(CommandContext& ctx, const PrimitiveShape& shape, std::string& why);

    Kind m_kind;
    std::unique_ptr<Command> m_inner;
    SubDFaceCounts m_counts;
    Prompt m_last;
    std::string m_pending;
    bool m_made = false;
};

// ToSubD (meshes, surfaces, polysurfaces -> SubD) and ToNURBS (SubD -> polysurface). Options Corners=Smooth|Sharp
// (ToSubD), Merge=Yes|No (ToNURBS, card FORMFIX: neighbouring patches that are one smooth piece made one surface, see
// subdToBrep) and DeleteInput=Yes|No.
class SubDConvertCommand : public Command {
public:
    enum class Kind { ToSubD, ToNURBS };
    explicit SubDConvertCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::ToSubD ? "ToSubD" : "ToNURBS"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    static bool& sharpCorners();
    static bool& deleteInput();
    static bool& mergePatches();

private:
    Prompt prompt() const;
    std::vector<ObjectId> targets(const Document& doc) const;
    Step run(CommandContext& ctx);
    Kind m_kind;
    bool m_sharp = sharpCorners(), m_delete = deleteInput(), m_merge = mergePatches();  // this run's; kept for the next when it finishes
};

// SubDDisplayToggle: the selected SubD objects (all of them when none is selected) shown flat as their control net,
// or smooth again. SelSubD: selects every SubD object.
class SubDSmallCommand : public Command {
public:
    enum class Kind { DisplayToggle, Select };
    explicit SubDSmallCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::DisplayToggle ? "SubDDisplayToggle" : "SelSubD"; }
    bool recordsUndo() const override { return m_kind == Kind::DisplayToggle; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
};

}  // namespace dn

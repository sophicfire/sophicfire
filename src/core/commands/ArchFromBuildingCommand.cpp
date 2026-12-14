// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 53D (docs/commands/batch53_plan.md): ArchFromBuilding makes a BuildingFromMass building (or one baked from the
// Building Rules node) into architecture objects: levels, slabs, rooms, stairs, columns and beams, curtain walls
// (core/arch/ArchFromBuilding.h). Select any of its pieces (or its mass) and press Enter; Enter with nothing selected
// takes every such building of the model. One undo step.
#include "core/arch/ArchFromBuilding.h"
#include "core/commands/ArchCommandBase.h"

namespace dn {

namespace {

using namespace archcmd;

class ArchFromBuildingCommand : public ArchCommand {
public:
    ArchFromBuildingCommand() : ArchCommand("ArchFromBuilding")
    {
        addOpt(text("Parts", "", true));
        addOpt(choice("Columns", "", {"Structure", "Grid", "None"}, "Structure"));
        addOpt(num("Spacing", ""));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Prompt p = prompt();
        if (!ctx.doc.selected().empty() && ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt(), tr("Select the building (any of its pieces, or its mass) and press Enter."));
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select the building to make into objects (any of its pieces, or its mass). Press Enter (nothing selected: every building)");
        p.options = states();
        p.selectObjects = true;
        return p;
    }
    Step run(CommandContext& ctx)
    {
        arch::frombuilding::Options o;
        if (const Opt* p = opt("Parts"); p && !p->value.empty()) o.parts = p->value;
        if (const Opt* c = opt("Columns"); c && !c->value.empty()) o.columns = lower(c->value);
        if (const Opt* s = opt("Spacing"); s && !s->value.empty())
            if (auto n = parseNumber(s->value)) o.spacing = *n;
        const std::vector<ObjectId> among = ctx.doc.selected();
        const auto r = arch::frombuilding::convert(ctx.doc, among, o);
        if (!r.ok) return cancelled(r.why);
        ctx.doc.setSelection({});
        return done(r.said);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ArchFromBuilding", dn::ArchFromBuildingCommand())

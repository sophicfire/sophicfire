// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ZebraCommands.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {

const char* const kWidths[3] = {"Thin", "Medium", "Thick"};

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

Prompt ZebraCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    p.text = "Select surfaces, polysurfaces and meshes for zebra stripes. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Direction", ctx.doc.zebraHorizontal() ? "Horizontal" : "Vertical"}, {"Stripes", kWidths[ctx.doc.zebraWidth()]}};
    return p;
}

Step ZebraCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return cont(prompt(ctx));
}

Step ZebraCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "direction")) ctx.doc.setZebraStyle(!ctx.doc.zebraHorizontal(), ctx.doc.zebraWidth());
        else if (isOption(in.text, "stripes")) ctx.doc.setZebraStyle(ctx.doc.zebraHorizontal(), (ctx.doc.zebraWidth() + 1) % 3);
        else return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(ctx));
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return turnOn(ctx);
}

Step ZebraCommand::turnOn(CommandContext& ctx)
{
    size_t on = 0, skipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (o && (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()))) {
            ctx.doc.setZebra(id, true);
            ++on;
        } else {
            ++skipped;
        }
    }
    ctx.doc.clearSelection();
    std::string msg = "Zebra on for " + std::to_string(on) + (on == 1 ? " object." : " objects.");
    if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " skipped: not a surface or mesh.";
    return {on ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

Step ZebraOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithZebra().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allZebraOff();
    return {Step::State::Done, {}, n ? "Zebra stripes off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had zebra stripes on.")};
}

}  // namespace dn

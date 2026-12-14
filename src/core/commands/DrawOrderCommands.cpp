// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BringToFront, SendToBack, BringForward, SendBackward, ClearDrawOrder (docs/commands/draw_order.md).
#include "core/Command.h"
#include "core/DrawOrder.h"

namespace dn {

namespace {

class DrawOrderCommand : public Command {
public:
    enum class Kind { Front, Back, Forward, Backward, Clear };
    explicit DrawOrderCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Front: return "BringToFront";
        case Kind::Back: return "SendToBack";
        case Kind::Forward: return "BringForward";
        case Kind::Backward: return "SendBackward";
        case Kind::Clear: return "ClearDrawOrder";
        }
        return "";
    }

    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return {Step::State::Continue, prompt(), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
            return apply(ctx);
        }
        return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_kind == Kind::Clear ? "Select objects to clear their draw order. Press Enter when done"
                                       : "Select objects to change their draw order. Press Enter when done";
        p.selectObjects = true;
        return p;
    }

    Step apply(CommandContext& ctx)
    {
        const auto ids = ctx.doc.selected();
        const int total = int(ids.size());
        auto objects = [](int n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); };
        std::string msg;
        switch (m_kind) {
        case Kind::Front: msg = objects(bringToFront(ctx.doc, ids)) + " brought to the front."; break;
        case Kind::Back: msg = objects(sendToBack(ctx.doc, ids)) + " sent to the back."; break;
        case Kind::Forward:
        case Kind::Backward: {
            // Overlap is judged as seen in the active viewport's construction plane (a plan view's is its own plane).
            const bool up = m_kind == Kind::Forward;
            const int n = up ? bringForward(ctx.doc, ids, ctx.cplane) : sendBackward(ctx.doc, ids, ctx.cplane);
            msg = objects(n) + (up ? " brought forward." : " sent backward.");
            if (n < total)
                msg += " " + std::to_string(total - n) + (up ? " had nothing overlapping above." : " had nothing overlapping below.");
            break;
        }
        case Kind::Clear: clearDrawOrder(ctx.doc, ids); msg = "Draw order cleared for " + objects(total) + "."; break;
        }
        return {Step::State::Done, {}, msg};
    }

    Kind m_kind;
};

}  // namespace

}  // namespace dn

DN_COMMAND("BringToFront", dn::DrawOrderCommand(dn::DrawOrderCommand::Kind::Front))
DN_COMMAND("SendToBack", dn::DrawOrderCommand(dn::DrawOrderCommand::Kind::Back))
DN_COMMAND("BringForward", dn::DrawOrderCommand(dn::DrawOrderCommand::Kind::Forward))
DN_COMMAND("SendBackward", dn::DrawOrderCommand(dn::DrawOrderCommand::Kind::Backward))
DN_COMMAND("ClearDrawOrder", dn::DrawOrderCommand(dn::DrawOrderCommand::Kind::Clear))

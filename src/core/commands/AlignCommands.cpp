// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AlignCommands.h"

#include <algorithm>
#include <cctype>

#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const std::pair<const char*, AlignMode> kModes[] = {
    {"Left", AlignMode::Left},
    {"Right", AlignMode::Right},
    {"Top", AlignMode::Top},
    {"Bottom", AlignMode::Bottom},
    {"HorizontalCenters", AlignMode::HorizontalCenters},
    {"VerticalCenters", AlignMode::VerticalCenters},
    {"Centers", AlignMode::Centers},
};

// The mode a flyout button's arguments name ("Horizontal centers", "Left" ...).
std::optional<AlignMode> modeFromArgs(std::string a)
{
    a = lower(a);
    a.erase(std::remove(a.begin(), a.end(), ' '), a.end());
    if (a.empty()) return std::nullopt;
    for (const auto& [name, m] : kModes)
        if (lower(name) == a) return m;
    return std::nullopt;
}

}  // namespace

// ---- Align

Prompt AlignCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to align. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Mode:
        p.text = "Alignment";
        for (const auto& [name, m] : kModes) p.options.push_back({name, {}});
        break;
    case Stage::Target: p.text = "Point to align to. Press Enter to align to the objects' extent"; break;
    }
    return p;
}

Step AlignCommand::start(CommandContext& ctx, const std::string& args)
{
    m_mode = modeFromArgs(args);
    m_units = alignUnits(ctx.doc, ctx.doc.selected());
    if (m_units.empty()) return {Step::State::Continue, prompt(), {}};
    return next(ctx);
}

Step AlignCommand::next(CommandContext&)
{
    m_stage = m_mode ? Stage::Target : Stage::Mode;
    return {Step::State::Continue, prompt(), {}};
}

Step AlignCommand::make(CommandContext& ctx, const std::optional<ON_3dPoint>& to)
{
    const auto moves = alignMoves(ctx.doc, m_units, ctx.cplane, *m_mode, to);
    const size_t n = applyMoves(ctx.doc, m_units, moves);
    return {Step::State::Done, {}, count(n, "object", "objects") + " moved."};
}

Step AlignCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
        m_units = alignUnits(ctx.doc, ctx.doc.selected());
        if (m_units.empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
        return next(ctx);
    case Stage::Mode:
        if (in.kind == Input::Kind::Text)
            for (const auto& [name, m] : kModes)
                if (isOption(in.text, name)) {
                    m_mode = m;
                    m_stage = Stage::Target;
                    return {Step::State::Continue, prompt(), {}};
                }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        return {Step::State::Continue, prompt(), "Choose how to align them."};
    case Stage::Target: {
        if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
        if (in.kind == Input::Kind::Point) return make(ctx, in.point);
        if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return make(ctx, *p);
        return {Step::State::Continue, prompt(), "Unknown input: \"" + in.text + "\""};
    }
    }
    return {Step::State::Continue, prompt(), {}};
}

Preview AlignCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Target || !m_mode) return pv;
    // Where they would go: to the cursor, or (cursor elsewhere) to their extent.
    const auto moves = alignMoves(ctx.doc, m_units, ctx.cplane, *m_mode,
                                  cursor.IsValid() ? std::optional<ON_3dPoint>(cursor) : std::nullopt);
    for (size_t i = 0; i < m_units.size(); ++i)
        for (ObjectId id : m_units[i])
            if (const Object* o = ctx.doc.find(id))
                for (PreviewPolyline pl : wireframe(*o->geometry)) {
                    for (ON_3dPoint& p : pl) p += moves[i];
                    pv.shapes.push_back(std::move(pl));
                }
    pv.highlight = true;
    return pv;
}

// ---- Distribute

Prompt DistributeCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select objects to distribute (3 or more). Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Direction <X>";
    p.options = {{"X", {}}, {"Y", {}}, {"Mode", m_gaps ? "Gaps" : "Centers"}};
    return p;
}

Step DistributeCommand::start(CommandContext& ctx, const std::string&)
{
    m_units = alignUnits(ctx.doc, ctx.doc.selected());
    if (m_units.size() >= 3) m_selecting = false;
    return {Step::State::Continue, prompt(), {}};
}

Step DistributeCommand::make(CommandContext& ctx, bool alongX)
{
    const size_t n = applyMoves(ctx.doc, m_units, distributeMoves(ctx.doc, m_units, ctx.cplane, alongX, m_gaps));
    return {Step::State::Done, {}, count(n, "object", "objects") + " moved."};
}

Step DistributeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
        m_units = alignUnits(ctx.doc, ctx.doc.selected());
        if (m_units.size() < 3) return {Step::State::Cancelled, {}, "Distribute needs at least three objects (or groups)."};
        m_selecting = false;
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind == Input::Kind::Enter) return make(ctx, true);
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "mode")) {
            m_gaps = !m_gaps;
            return {Step::State::Continue, prompt(), {}};
        }
        if (isOption(in.text, "gaps")) {
            m_gaps = true;
            return {Step::State::Continue, prompt(), {}};
        }
        if (isOption(in.text, "centers")) {
            m_gaps = false;
            return {Step::State::Continue, prompt(), {}};
        }
        if (lower(in.text) == "x") return make(ctx, true);
        if (lower(in.text) == "y") return make(ctx, false);
    }
    return {Step::State::Continue, prompt(), "Type X or Y, or press Enter."};
}

}  // namespace dn

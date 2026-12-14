// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DraftAngleCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const char* const kModes[3] = {"CPlaneZ", "WorldZ", "Pick"};

// Remembered while the program runs (docs/commands/draft_angle.md, items 1 and 2).
struct Kept {
    int mode = 0;
    bool flip = false;
    double lo = 0, hi = 3;
    ON_3dVector picked = ON_3dVector::ZAxis;
};
Kept& kept()
{
    static Kept k;
    return k;
}

}  // namespace

ON_3dVector DraftAngleAnalysisCommand::direction(const CommandContext& ctx) const
{
    ON_3dVector d = m_mode == Mode::WorldZ ? ON_3dVector::ZAxis : m_mode == Mode::Pick ? m_picked : ctx.cplane.zaxis;
    if (!d.Unitize()) d = ON_3dVector::ZAxis;
    return m_flip ? -d : d;
}

void DraftAngleAnalysisCommand::keep() const
{
    kept() = {int(m_mode), m_flip, m_min, m_max, m_picked};
}

Prompt DraftAngleAnalysisCommand::prompt() const
{
    Prompt p;
    switch (m_ask) {
    case Ask::Min: p.text = "Angle below which faces are red, in degrees"; return p;
    case Ask::Max: p.text = "Angle above which faces are green, in degrees"; return p;
    case Ask::PickStart: p.text = "Start of the pull direction"; return p;
    case Ask::PickEnd: p.text = "End of the pull direction"; return p;
    case Ask::Objects: break;
    }
    p.text = "Select surfaces, polysurfaces or meshes for draft angle colours. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Direction", kModes[int(m_mode)]}, {"Min", num(m_min)}, {"Max", num(m_max)}, {"Flip", m_flip ? "Yes" : "No"}};
    return p;
}

Step DraftAngleAnalysisCommand::start(CommandContext& ctx, const std::string&)
{
    const Kept& k = kept();
    m_mode = Mode(k.mode);
    m_flip = k.flip;
    m_min = k.lo;
    m_max = k.hi;
    m_picked = k.picked;
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return cont(prompt());
}

Step DraftAngleAnalysisCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::Objects) {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            m_ask = Ask::Objects;
            return cont(prompt());
        }
        if (m_ask == Ask::Min || m_ask == Ask::Max) {
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v < -90 || *v > 90) return cont(prompt(), "Type an angle from -90 to 90.");
            if (m_ask == Ask::Min) m_min = *v;
            else m_max = *v;
            if (m_max < m_min) std::swap(m_min, m_max);
            m_ask = Ask::Objects;
            return cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick a point.");
        ctx.lastPoint = p;
        if (m_ask == Ask::PickStart) {
            m_pickStart = *p;
            m_ask = Ask::PickEnd;
            return cont(prompt());
        }
        ON_3dVector d = *p - m_pickStart;
        if (!d.Unitize()) return cont(prompt(), "Pick a point away from the first.");
        m_picked = d;
        m_mode = Mode::Pick;
        m_ask = Ask::Objects;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "direction")) {
            m_mode = Mode((int(m_mode) + 1) % 3);
            if (m_mode == Mode::Pick) m_ask = Ask::PickStart;
            return cont(prompt());
        }
        for (int i = 0; i < 3; ++i)
            if (isOption(in.text, kModes[i]) && std::string(in.text).size() > 1) {
                m_mode = Mode(i);
                if (m_mode == Mode::Pick) m_ask = Ask::PickStart;
                return cont(prompt());
            }
        if (isOption(in.text, "min")) m_ask = Ask::Min;
        else if (isOption(in.text, "max")) m_ask = Ask::Max;
        else if (isOption(in.text, "flip")) m_flip = !m_flip;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty()) {  // only the options changed: the colours shown follow them
        if (!ctx.doc.anyDraftAngleAnalysis()) return {Step::State::Cancelled, {}, {}};
        ctx.doc.setDraftStyle(direction(ctx), m_min, m_max);
        keep();
        return {Step::State::Done, {}, {}};
    }
    return turnOn(ctx);
}

Step DraftAngleAnalysisCommand::turnOn(CommandContext& ctx)
{
    size_t on = 0, skipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (o && (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()))) {
            ctx.doc.setDraftAngleAnalysis(id, true);
            ++on;
        } else {
            ++skipped;
        }
    }
    ctx.doc.clearSelection();
    const ON_3dVector d = direction(ctx);
    ctx.doc.setDraftStyle(d, m_min, m_max);
    keep();
    char dir[96];
    std::snprintf(dir, sizeof dir, "(%.3g, %.3g, %.3g)", std::abs(d.x) < 1e-12 ? 0.0 : d.x, std::abs(d.y) < 1e-12 ? 0.0 : d.y,
                  std::abs(d.z) < 1e-12 ? 0.0 : d.z);
    std::string msg = "Draft angle colours on for " + std::to_string(on) + (on == 1 ? " object." : " objects.");
    if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " skipped: not a surface, polysurface or mesh.";
    if (on)
        msg += " Pull direction " + std::string(dir) + " (" + kModes[int(m_mode)] + (m_flip ? ", flipped" : "") + "); red below " + num(m_min) +
               "°, green above " + num(m_max) + "°.";
    return {on ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

Step DraftAngleAnalysisOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithDraftAngleAnalysis().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allDraftAngleAnalysisOff();
    return {Step::State::Done, {}, n ? "Draft angle colours off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had draft angle colours on.")};
}

}  // namespace dn

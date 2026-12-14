// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DirCommands.h"

#include <algorithm>
#include <cctype>

#include "core/Direction.h"

namespace dn {

namespace {

bool isOption(const std::string& typed, const char* name)
{
    std::string t = typed;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !t.empty() && n.rfind(t, 0) == 0;
}
Prompt selecting(const char* text)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    return p;
}
bool directed(const Object* o)
{
    return o && (ON_Curve::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()));
}
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Turns one object round; false (with `why`) if it cannot be.
bool flipOne(Document& doc, ObjectId id, std::string& why)
{
    const Object* o = doc.find(id);
    if (!o) return false;
    auto g = flipped(*o->geometry, why);
    return g && doc.replace(id, *g);
}

}  // namespace

// ---- Dir

Prompt DirCommand::prompt() const
{
    if (m_selecting) return selecting("Select curves and surfaces to show their direction. Press Enter when done");
    Prompt p;
    p.text = "Click an object to turn it round. Press Enter when done";
    p.pickCurve = true;  // a click picks the object under the cursor (curves, edges, points)
    p.options = {{"Flip", ""}};
    return p;
}

void DirCommand::take(const CommandContext& ctx)
{
    for (ObjectId id : ctx.doc.selected())
        if (directed(ctx.doc.find(id))) m_objects.push_back(id);
}

Step DirCommand::start(CommandContext& ctx, const std::string&)
{
    take(ctx);
    if (!m_objects.empty()) m_selecting = false;
    return {Step::State::Continue, prompt(), {}};
}

Step DirCommand::input(CommandContext& ctx, const Input& in)
{
    // Esc as Enter: the turns already made stay.
    if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && !m_selecting)) return {Step::State::Done, {}, {}};
    if (m_selecting) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
        take(ctx);
        if (m_objects.empty()) return {Step::State::Cancelled, {}, "No curves or surfaces selected."};
        m_selecting = false;
        return {Step::State::Continue, prompt(), {}};
    }
    std::string why;
    if (in.kind == Input::Kind::Text) {
        if (!isOption(in.text, "flip")) return {Step::State::Continue, prompt(), "Unknown input: \"" + in.text + "\""};
        size_t n = 0;
        for (ObjectId id : m_objects) n += flipOne(ctx.doc, id, why);
        return {Step::State::Continue, prompt(), count(n, "object", "objects") + " turned round." + (why.empty() ? "" : " " + why)};
    }
    if (in.kind == Input::Kind::Curve) {
        if (!in.object || std::find(m_objects.begin(), m_objects.end(), in.object) == m_objects.end())
            return {Step::State::Continue, prompt(), "Click one of the objects showing arrows."};
        if (!flipOne(ctx.doc, in.object, why)) return {Step::State::Continue, prompt(), why};
        return {Step::State::Continue, prompt(), {}};
    }
    return {Step::State::Continue, prompt(), {}};
}

Preview DirCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (ObjectId id : m_objects)
        if (const Object* o = ctx.doc.find(id))
            for (const DirMark& m : directionMarks(*o->geometry)) {
                if (m.start) pv.dots.push_back(m.at);
                else pv.arrows.push_back({m.at, m.dir, m.size});
            }
    return pv;
}

// ---- Flip

Step FlipCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return flip(ctx);
    return {Step::State::Continue, selecting("Select curves and surfaces to flip. Press Enter when done"), {}};
}

Step FlipCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter)
        return {Step::State::Continue, selecting("Select curves and surfaces to flip. Press Enter when done"),
                "Select objects in a viewport, then press Enter."};
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return flip(ctx);
}

Step FlipCommand::flip(CommandContext& ctx)
{
    size_t n = 0, skipped = 0;
    std::string why, last;
    for (ObjectId id : ctx.doc.selected()) {
        if (flipOne(ctx.doc, id, why)) ++n;
        else {
            ++skipped;
            last = why;
        }
        why.clear();
    }
    std::string msg = count(n, "object", "objects") + " flipped.";
    if (skipped) msg += " " + count(skipped, "object", "objects") + " left as " + (skipped == 1 ? "it was" : "they were") + ": " + last;
    return {n ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

// ---- ShowDir, ShowDirOff

Step ShowDirCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return input(ctx, Input::enter());
    return {Step::State::Continue, selecting("Select objects to keep showing their direction. Press Enter when done"), {}};
}

Step ShowDirCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter)
        return {Step::State::Continue, selecting("Select objects to keep showing their direction. Press Enter when done"), {}};
    size_t n = 0;
    for (ObjectId id : ctx.doc.selected())
        if (directed(ctx.doc.find(id))) {
            ctx.doc.setShowDir(id, true);
            ++n;
        }
    return {Step::State::Done, {}, count(n, "object shows", "objects show") + " its direction (ShowDirOff turns it off)."};
}

Step ShowDirOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithShowDir().size();  // card 39M2a: said, so the answer is not empty
    for (ObjectId id : ctx.doc.objectsWithShowDir()) ctx.doc.setShowDir(id, false);
    return {Step::State::Done, {}, n ? "Direction arrows off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had its direction arrows shown.")};
}

}  // namespace dn

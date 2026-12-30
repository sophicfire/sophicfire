// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoveCommand.h"
#include "core/Cage.h"

#include <algorithm>
#include <cctype>
#include <memory>

#include "core/ControlPoints.h"
#include "core/Modifiers.h"  // card 62B: copies carry the modifier stack (Reference=Yes: shared)
#include "core/Picking.h"
#include "core/SurfaceTools.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::unique_ptr<ON_Geometry> translated(const ON_Geometry& g, const ON_3dVector& d)
{
    std::unique_ptr<ON_Geometry> out(ON_Geometry::Cast(g.Duplicate()));
    if (out) out->Transform(ON_Xform::TranslationTransformation(d));
    return out;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

// The normal of face `face` of brep object `id` at (nearest) `at`, the way the face shows (its reversal applied).
std::optional<ON_3dVector> faceNormalAt(const Document& doc, ObjectId id, int face, const ON_3dPoint& at)
{
    const Object* o = doc.find(id);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return std::nullopt;
    const ON_BrepFace& f = b->m_F[face];
    double u = 0, v = 0;
    if (!f.SurfaceOf()) return std::nullopt;
    nearestOnSurface(*f.SurfaceOf(), at, u, v);
    ON_3dVector n = f.SurfaceOf()->NormalAt(u, v);  // the surface's normal: the face's reversal applied here
    if (f.m_bRev) n = -n;
    if (!n.Unitize()) return std::nullopt;
    return n;
}

}  // namespace

Prompt MoveCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = m_copy ? tr("Select objects to copy. Press Enter when done") : tr("Select objects to move. Press Enter when done");
        p.selectObjects = true;
        return p;
    case Stage::From:
        if (m_alongNormal) {
            p.text = m_copy ? tr("Point on surface to copy from") : tr("Point on surface to move from");
            p.faceUnderCursor = true;
            break;
        }
        p.text = m_copy ? tr("Point to copy from") : tr("Point to move from");
        break;
    case Stage::To:
        if (m_length) p.text = m_copy ? tr("Direction to copy") : tr("Direction to move");
        else if (m_copy && !m_copies.empty()) p.text = tr("Point to copy to. Press Enter when done");
        else p.text = m_copy ? tr("Point to copy to") : tr("Point to move to");
        break;
    }
    p.options = {{"Vertical", m_vertical ? "Yes" : "No"}};
    if (!m_copy && m_stage == Stage::From) p.options.push_back({"Normal", m_alongNormal ? "Yes" : "No"});
    // Batch 27B (docs/commands/mcp_ai_modeling.md): InPlace offered at the first point too, so it can be typed (and
    // "Copy InPlace=Yes" given) as well as started with.
    if (m_copy && m_stage == Stage::From) p.options.push_back({"InPlace", {}});
    // Card 62B (docs/commands/batch62_live_modeling.md): Reference=Yes makes reference copies, sharing the original's base
    // and modifier layers (not remembered: No each time).
    if (m_copy && (m_stage == Stage::From || m_stage == Stage::To)) p.options.push_back({"Reference", m_reference ? "Yes" : "No"});
    if (m_copy && (m_stage == Stage::From || m_stage == Stage::To)) p.options.push_back({"Multiple", m_multiple.value_or(true) ? "Yes" : "No"});
    // Along a surface's normal: the cursor runs on the line of the normal through the base point.
    if (m_stage == Stage::To && m_normal) p.constrainTo = ON_Line(m_from, m_from + *m_normal);
    return p;
}

bool MoveCommand::toggleOption(const std::string& typed)
{
    const std::string t = lower(typed);
    if (m_copy && t.size() >= 3 && std::string("multiple").rfind(t, 0) == 0) {  // card CMDFIX2 (7)
        m_multiple = !m_multiple.value_or(true);
        return true;
    }
    if (m_copy && t.size() >= 3 && std::string("reference").rfind(t, 0) == 0) {  // card 62B
        m_reference = !m_reference;
        return true;
    }
    if (!t.empty() && std::string("vertical").rfind(t, 0) == 0) {
        m_vertical = !m_vertical;
        if (m_vertical) m_alongNormal = false;
        return true;
    }
    if (!m_copy && m_stage == Stage::From && !t.empty() && std::string("normal").rfind(t, 0) == 0) {
        m_alongNormal = !m_alongNormal;
        if (m_alongNormal) m_vertical = false;
        return true;
    }
    return false;
}

Step MoveCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("vertical") != std::string::npos) m_vertical = true;
    if (!m_copy && a.find("normal") != std::string::npos) m_alongNormal = true;
    m_objects = m_copy ? ctx.doc.selected() : transformTargets(ctx.doc);  // Copy copies objects, not points
    if (m_copy && a.find("inplace") != std::string::npos) {
        // Copy, InPlace: a copy of each selected object in the same place, at once.
        if (m_objects.empty()) return {Step::State::Cancelled, {}, tr("Select objects before Copy InPlace.")};
        apply(ctx, ON_3dVector::ZeroVector);
        return finish(ctx);
    }
    m_stage = m_objects.empty() ? Stage::Select : Stage::From;
    return cont(prompt());
}

std::optional<ON_3dVector> MoveCommand::displacement(const CommandContext& ctx, const ON_3dPoint& to) const
{
    ON_3dVector d = to - m_from;
    if (m_normal) {
        // Along the surface's normal: how far the point lies along it (or the typed length).
        const double len = m_length ? *m_length : d * *m_normal;
        d = *m_normal * len;
    } else if (m_vertical) {
        // Along the construction plane normal; the picked distance or the typed length sets how far.
        const double len = m_length ? *m_length : d.Length();
        d = ctx.cplane.zaxis * len;
    } else if (m_length) {
        if (!d.Unitize()) return std::nullopt;
        d *= *m_length;
    }
    if (d.Length() <= ctx.doc.absoluteTolerance()) return std::nullopt;
    return d;
}

void MoveCommand::apply(CommandContext& ctx, const ON_3dVector& d)
{
    std::vector<std::pair<ObjectId, ObjectId>> made;  // (original, copy): copies form groups of their own
    // Moved in place, a cage's captives that move with it are left to it (docs/commands/cage_edit.md).
    for (ObjectId id : m_copy ? m_objects : withoutCaptivesOfMoved(ctx.doc, m_objects)) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        auto moved = m_copy ? translated(*o->geometry, d)
                            : transformedTarget(ctx.doc, id, ON_Xform::TranslationTransformation(d));
        if (!moved) {
            if (!m_copy && movesPointsOnly(ctx.doc, id)) m_failed = true;
            continue;
        }
        const ON_Xform xf = ON_Xform::TranslationTransformation(d);
        if (m_copy) {
            const ON_Plane frame = transformedFrame(o->frame, xf);
            const int linetype = o->linetype;
            const std::string name = o->name;
            const ON_Color color = o->color;
            const auto look = o->fileLook;
            if (ObjectId c = ctx.doc.add(*moved, o->layer, &frame, o->broken)) {  // a broken one's copy: kept, marked
                ctx.doc.setObjectFileLook(c, look, &xf);
                ctx.doc.copyAttributes(c, linetype, name, color);
                carryStack(ctx.doc, id, c, xf, m_reference);  // card 62B: its own stack, or shared (Reference=Yes)
                m_copies.push_back(c);
                made.push_back({id, c});
            }
        } else {
            ctx.doc.replace(id, *moved, movesPointsOnly(ctx.doc, id) ? nullptr : &xf);
        }
    }
    ctx.doc.copyGroups(made);
}

Step MoveCommand::finish(CommandContext& ctx)
{
    if (m_copy) {
        ctx.doc.setSelection(m_copies);  // what you work on next is usually the copies
        const size_t n = m_copies.size();
        return {Step::State::Done, {}, n == 1 ? tr("1 copy made.") : tr("%1 copies made.", n)};
    }
    return {Step::State::Done, {}, m_failed ? pointsNotMovedWhy() : std::string()};
}

bool MoveCommand::multiple(const CommandContext& ctx) const
{
    if (m_multiple) return *m_multiple;
    return ctx.lineWordsLeft != 0;  // the last word of a typed line: one copy, done
}

Step MoveCommand::afterCopy(CommandContext& ctx)
{
    if (!multiple(ctx)) return finish(ctx);
    return cont(prompt());
}

Step MoveCommand::input(CommandContext& ctx, const Input& in)
{
    // Card CMDFIX2 (7): Multiple=Yes|No read here at any prompt (typed with the name it reaches the first one, Select).
    if (m_copy && in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t.rfind("multiple=", 0) == 0) {
            const std::string v = t.substr(9);
            if (v == "yes" || v == "y" || v == "true" || v == "1") m_multiple = true;
            else if (v == "no" || v == "n" || v == "false" || v == "0") m_multiple = false;
            else return cont(prompt(), tr("Multiple is Yes or No."));
            return cont(prompt());
        }
    }
    if (in.kind == Input::Kind::Escape) {
        // Copies already placed are kept, as with Enter; a Move in progress is abandoned.
        if (m_copy && !m_copies.empty()) return finish(ctx);
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_stage = Stage::From;
            return cont(prompt());
        }
        return cont(prompt(), tr("Select objects in a viewport, then press Enter."));
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_copy && !m_copies.empty()) return finish(ctx);
        return {Step::State::Cancelled, {}, {}};
    }

    if (m_stage == Stage::From && m_alongNormal) {
        // Move Normal: the base point must be on a surface; its normal there sets the direction.
        if (in.kind == Input::Kind::Text && toggleOption(in.text)) return cont(prompt());
        if (in.kind != Input::Kind::Face) return cont(prompt(), tr("Click a point on a surface."));
        const auto n = faceNormalAt(ctx.doc, in.object, in.part, in.point);
        if (!n) return cont(prompt(), tr("No normal there; click a point on a surface."));
        m_normal = n;
        m_from = in.point;
        m_stage = Stage::To;
        ctx.lastPoint = m_from;
        return cont(prompt());
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (toggleOption(in.text)) return cont(prompt());
        if (m_copy && m_stage == Stage::From && in.kind == Input::Kind::Text && lower(in.text).size() >= 3 &&
            std::string("inplace").rfind(lower(in.text), 0) == 0) {  // batch 27B: InPlace typed at the first point
            apply(ctx, ON_3dVector::ZeroVector);
            return finish(ctx);
        }
        if (m_stage == Stage::To) {
            if (auto n = parseNumber(in.text)) {
                if (m_vertical || m_normal) {
                    // Vertical (or along a surface's normal) with a typed distance applies at once; negative goes back.
                    m_length = *n;
                    auto d = displacement(ctx, m_from);
                    m_length.reset();
                    if (!d) return cont(prompt(), tr("The distance must not be zero."));
                    apply(ctx, *d);
                    return m_copy ? afterCopy(ctx) : finish(ctx);
                }
                if (std::abs(*n) <= ctx.doc.absoluteTolerance()) return cont(prompt(), tr("The distance must not be zero."));
                m_length = std::abs(*n);
                return cont(prompt());
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
    }

    if (m_stage == Stage::From) {
        m_from = *point;
        m_stage = Stage::To;
        ctx.lastPoint = m_from;  // relative input ("r10,0") is measured from the base point
        return cont(prompt());
    }
    auto d = displacement(ctx, *point);
    ctx.lastPoint = m_from;  // Copy: every target is relative to the original base point
    if (!d) return cont(prompt(), tr("That point is the base point; pick another."));
    apply(ctx, *d);
    m_length.reset();
    if (m_copy) return afterCopy(ctx);
    return finish(ctx);
}

Preview MoveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::To || !cursor.IsValid()) return pv;
    pv.markers = {m_from};
    auto d = displacement(ctx, cursor);
    if (!d) return pv;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (!m_copy && movesPointsOnly(ctx.doc, id)) {
            if (auto g = transformedTarget(ctx.doc, id, ON_Xform::TranslationTransformation(*d))) pv.shapes.push_back(displayPoints(*g));
            continue;
        }
        for (PreviewPolyline pl : wireframe(*o->geometry)) {
            for (ON_3dPoint& p : pl) p += *d;
            pv.shapes.push_back(std::move(pl));
        }
    }
    pv.highlight = true;   // where the objects are going stands out
    pv.quiet = m_objects;  // and the originals are drawn plainly meanwhile
    pv.guides.push_back({m_from, m_from + *d});  // the move vector
    pv.readout = lengthText(ctx.doc, d->Length());
    return pv;
}

}  // namespace dn

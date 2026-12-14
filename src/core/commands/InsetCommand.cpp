// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "InsetCommand.h"

#include <algorithm>
#include <cctype>

#include "core/Inset.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SubDEdit.h"
#include "core/SubDInset.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

bool& cornerLines()
{
    static bool lines = false;  // Corners=None by default (2026-11-11); kept while the program runs
    return lines;
}

std::string facesWord(int n) { return std::to_string(n) + (n == 1 ? " SubD face" : " SubD faces"); }

}  // namespace

// What subdInsetOf gave, and what it was made from: made again when the picked faces, their SubD or the way it shows
// change.
struct InsetCommand::Cached {
    std::vector<SubDPart> parts;
    std::vector<std::shared_ptr<const ON_Geometry>> geometry;
    std::vector<bool> net;
    unsigned generation = 0;
    SubDInset inset;
};

const SubDInset& InsetCommand::subdNow(const CommandContext& ctx) const
{
    Cached now;
    now.generation = subdViewGeneration();
    for (const SubDPart& part : ctx.doc.subdParts()) {
        if (part.kind != SubDPartFace) continue;
        if (now.parts.empty() || now.parts.back().id != part.id)
            if (const Object* o = ctx.doc.find(part.id)) now.geometry.push_back(o->geometry), now.net.push_back(subdNetShown(ctx.doc, *o));
        now.parts.push_back(part);
    }
    if (!m_cached || m_cached->parts != now.parts || m_cached->geometry != now.geometry || m_cached->net != now.net ||
        m_cached->generation != now.generation) {
        now.inset = subdInsetOf(ctx.doc);
        m_cached = std::make_shared<Cached>(std::move(now));
    }
    return m_cached->inset;
}

double InsetCommand::widthAt(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const SubDInset& in = subdNow(ctx);
    if (!ctx.cursorRay) return p.IsValid() ? subdInsetWidthNear(in, p) : 0;
    const auto v = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
    return subdInsetWidthAt(in, v ? knifeView(*v) : KnifeView{}, *ctx.cursorRay, ctx.pixelSize);
}

Prompt InsetCommand::prompt() const
{
    Prompt p;
    if (m_subd && m_picking) {
        p.text = "More SubD faces (a face again takes it out). Press Enter when done";
        p.subdParts = SubDPickFaces;
        p.noSnap = true;
        return p;
    }
    if (m_subd) {
        p.text = "Inset width for the picked SubD faces: move in from their edge and click, or type it";
        p.wantsRay = true;
        p.noSnap = true;
        return p;  // Corners is for polysurface faces only
    }
    if (!m_distance) {
        p.text = m_faces.empty() ? "Planar faces to inset (click, or drag a box), or faces of a SubD (click)"
                                 : "More faces of the same object (a face again takes it out). Press Enter when done";
        p.pickFaces = true;
        if (m_faces.empty()) p.subdParts = SubDPickFaces;
    } else {
        p.text = "Distance in from the edge (or a point on the face)";
        // A point given on the face itself (as seen in any view), not on the construction plane.
        if (!m_faces.empty()) p.hoverFace = std::make_pair(std::uint64_t(m_object), m_faces[0]);
    }
    p.options = {{"Corners", m_lines ? "Lines" : "None"}};
    return p;
}

Step InsetCommand::start(CommandContext& ctx, const std::string& args)
{
    m_lines = cornerLines();
    // SubD faces picked in face mode: they are what to inset (the prompt's face picking finds polysurface faces only).
    if (!partsByObject(ctx.doc, SubDPickFaces).empty()) {
        m_subd = true;
        if (auto n = parseNumber(args)) return finishSubD(ctx, *n);
        return cont(prompt());
    }
    return cont(prompt());
}

Step InsetCommand::finishSubD(CommandContext& ctx, double width)
{
    if (!(width > 0)) return cont(prompt(), "The inset width is a number above 0.");
    const SubDInset in = subdNow(ctx);
    if (in.objects.empty()) return cont(prompt(), "Those faces have no edge round them to pull in: take some out (a whole closed SubD has none).");
    if (!(width < in.most * (1 - 1e-9)))
        return cont(prompt(), "These faces take an inset of less than " + lengthText(ctx.doc, in.most, 4) + ": at " +
                                  lengthText(ctx.doc, width, 4) + " a face folds over or shrinks to nothing. Nothing was changed.");
    std::string why;
    if (!subdInsetMake(ctx.doc, in, width, why)) return {Step::State::Cancelled, {}, "Inset: the SubD could not be made again: " + why};
    const int regions = in.regionCount();
    std::string msg = facesWord(in.faceCount()) + " inset in " + std::to_string(regions) +
                      (regions == 1 ? " region" : " regions") + " by " + lengthText(ctx.doc, width, 4) +
                      ": a ring of faces round each; the inner faces are picked.";
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

double InsetCommand::distanceAt(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const ON_Brep* b = brepOf(ctx, m_object);
    return b && !m_faces.empty() ? distanceToFaceEdge(*b, m_faces[0], p) : -1;
}

Step InsetCommand::finish(CommandContext& ctx, double distance)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    InsetResult r = insetFaces(*b, m_faces, distance, m_lines, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    ctx.doc.replace(m_object, *r.brep);
    cornerLines() = m_lines;
    return {Step::State::Done, {}, std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " face inset." : " faces inset.")};
}

Step InsetCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_subd && !m_picking) {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Text) {
            if (auto n = parseNumber(in.text)) return finishSubD(ctx, *n);
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (p) return finishSubD(ctx, subdInsetHeld(subdNow(ctx), subdInsetWidthNear(subdNow(ctx), *p)));
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) {
            const double w = subdInsetHeld(subdNow(ctx), widthAt(ctx, in.point));
            if (w > 0) return finishSubD(ctx, w);
            return cont(prompt(), "Move in from the edge of the picked faces, then click.");
        }
        return cont(prompt(), "Click a place in from the edge, or type the inset width.");
    }
    if (m_picking || (!m_distance && m_faces.empty() && in.kind == Input::Kind::Face && ctx.doc.find(in.object) &&
                      ON_SubD::Cast(ctx.doc.find(in.object)->geometry.get()))) {
        // SubD faces clicked here (card 77P): picked as in face mode, so they show; a face again takes it out.
        if (in.kind == Input::Kind::Enter) {
            m_picking = false;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a SubD face, or press Enter when done.");
        if (const Object* o = ctx.doc.find(in.object); o && ON_SubD::Cast(o->geometry.get()) && in.part > 0) {
            if (!m_subd) {
                ctx.doc.clearSelection();
                ctx.doc.clearPointSelection();
            }
            const SubDPart part{in.object, SubDPartFace, unsigned(in.part)};
            ctx.doc.selectSubDPart(part, !ctx.doc.isSubDPartSelected(part));
        }
        m_subd = m_picking = !partsByObject(ctx.doc, SubDPickFaces).empty();
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text && lower(in.text) == "corners") {
        m_lines = !m_lines;
        return cont(prompt());
    }
    if (!m_distance) {
        if (in.kind == Input::Kind::Enter) {
            if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
            m_distance = true;
            return cont(prompt());
        }
        std::vector<std::pair<std::uint64_t, int>> picked;
        if (in.kind == Input::Kind::Face) picked.emplace_back(in.object, in.part);
        else if (in.kind == Input::Kind::Faces) picked = in.parts;
        else {
            return cont(prompt(), "Click a planar face of a polysurface, or a face of a SubD.");
        }
        for (const auto& [id, face] : picked) {
            if (!brepOf(ctx, id) || face < 0) continue;
            if (m_object && ObjectId(id) != m_object) continue;
            m_object = id;
            auto it = std::find(m_faces.begin(), m_faces.end(), face);
            if (it == m_faces.end()) m_faces.push_back(face);
            else if (in.kind == Input::Kind::Face) m_faces.erase(it);  // a click again takes it out; a box only adds
        }
        if (m_faces.empty()) m_object = 0;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text)
        if (auto n = parseNumber(in.text)) return finish(ctx, *n);
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Type a distance, or pick a point on the face.");
    const double d = distanceAt(ctx, *p);
    if (!(d > 0)) return cont(prompt(), "Pick a point on the face.");
    return finish(ctx, d);
}

Preview InsetCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_subd) {
        if (m_picking || (!ctx.cursorRay && !cursor.IsValid())) return pv;
        // The new edges as they will show, for the width under the cursor, held to what the faces take.
        const SubDInset& in = subdNow(ctx);
        const double asked = widthAt(ctx, cursor), w = subdInsetHeld(in, asked);
        pv.highlight = true;
        for (auto& line : subdInsetLook(in, w)) pv.shapes.push_back(std::move(line));
        pv.readout = lengthText(ctx.doc, w);
        if (asked > w) pv.readout += " (the most these faces take)";
        if (cursor.IsValid()) pv.labels.push_back({cursor, pv.readout});  // beside the cursor
        return pv;
    }
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (!m_distance || !cursor.IsValid()) {
        for (int f : m_faces)
            if (std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false)); one)
                for (auto& piece : wireframe(*one)) pv.shapes.push_back(std::move(piece));
        return pv;
    }
    const double d = distanceAt(ctx, cursor);
    if (!(d > 0)) return pv;
    std::string why;
    for (auto& c : insetLines(*b, m_faces, d, m_lines, ctx.doc.absoluteTolerance(), why)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    pv.readout = why.empty() ? lengthText(ctx.doc, d) : why;
    return pv;
}

}  // namespace dn

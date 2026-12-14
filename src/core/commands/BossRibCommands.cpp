// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Boss, Rib, MirrorHole (docs/commands/solid_boss_rib.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>

#include "core/BossRib.h"
#include "core/Command.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// "Name" or "Name=Value" typed for an option: the name (lower case, matched by its start) and the value (as typed).
struct Typed {
    std::string name, value;
};
Typed splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {lower(text), {}};
    return {lower(text.substr(0, eq)), text.substr(eq + 1)};
}
bool is(const std::string& typed, const char* option) { return !typed.empty() && lower(option).rfind(typed, 0) == 0; }

void addWire(Preview& pv, const ON_Brep* b)
{
    if (!b) return;
    for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
}

// Values kept while the program runs.
BossOptions& rememberedBoss()
{
    static BossOptions o;
    return o;
}
RibOptions& rememberedRib()
{
    static RibOptions o;
    return o;
}

// ---------------------------------------------------------------- Boss and Rib

class BossRibCommand : public Command {
public:
    explicit BossRibCommand(bool rib) : m_rib(rib), m_boss(rememberedBoss()), m_ribOpt(rememberedRib()) {}
    const char* name() const override { return m_rib ? "Rib" : "Boss"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) option(ctx, args);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_ask) {
            const std::string ask = m_ask;
            m_ask = nullptr;
            if (in.kind == Input::Kind::Text) {
                std::string why = setValue(ask, in.text);
                if (!why.empty()) return cont(prompt(), why);
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            std::string why = option(ctx, in.text);
            if (why == "?") {
                if (m_stage == Stage::Confirm) {
                    if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return side(ctx, *p);
                }
                return cont(prompt(), "Unknown option: \"" + in.text + "\"");
            }
            return cont(prompt(), why);
        }
        switch (m_stage) {
        case Stage::Curve: {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const ON_Curve* c = in.kind == Input::Kind::Curve ? curveOf(ctx, in.object) : nullptr;
            if (!c) return cont(prompt(), m_rib ? "Click an open planar curve." : "Click a closed planar curve.");
            ON_Plane pl;
            const double tol = ctx.doc.absoluteTolerance();
            if (m_rib && c->IsClosed()) return cont(prompt(), "The rib's curve must be open.");
            if (!m_rib && (!c->IsClosed() || !c->IsPlanar(&pl, tol))) return cont(prompt(), "The boss's curve must be closed and planar.");
            m_curve = in.object;
            m_stage = Stage::Solid;
            return cont(prompt());
        }
        case Stage::Solid: {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
            if (!b) return cont(prompt(), "Click a face of a solid.");
            if (!b->IsSolid()) return cont(prompt(), m_rib ? "Ribs are made in closed solids." : "Bosses are made on closed solids.");
            m_solid = in.object;
            m_stage = Stage::Confirm;
            return cont(prompt());
        }
        case Stage::Confirm:
            if (in.kind == Input::Kind::Point) return side(ctx, in.point);
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            return make(ctx);
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        // What is picked so far shown as picked (the selection's yellow, thick): the curve, then the solid's edges (the
        // user, 2026-11-15: nothing showed what had been picked).
        PreviewMarks picked;
        picked.color = ON_Color(255, 204, 0);
        picked.width = 2.6f;
        if (const ON_Curve* pc = m_curve ? curveOf(ctx, m_curve) : nullptr) picked.curves.push_back(std::shared_ptr<const ON_Curve>(pc->DuplicateCurve()));
        if (const ON_Brep* pb = m_solid ? brepOf(ctx, m_solid) : nullptr)
            for (int e = 0; e < pb->m_E.Count(); ++e)
                if (const ON_Curve* ec = pb->m_E[e].EdgeCurveOf()) {
                    std::shared_ptr<ON_Curve> d(ec->DuplicateCurve());
                    d->SetDomain(0, 1);
                    picked.curves.push_back(d);
                }
        if (!picked.curves.empty()) pv.marks.push_back(picked);
        if (m_stage != Stage::Confirm) return pv;
        const ON_Brep* b = brepOf(ctx, m_solid);
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!b || !c) return pv;
        BossRibResult r = shape(ctx, *b, *c);
        addWire(pv, r.added.get());
        pv.highlight = true;
        if (!r.added) pv.readout = r.why;
        return pv;
    }

private:
    enum class Stage { Curve, Solid, Confirm };

    Prompt prompt() const
    {
        Prompt p;
        if (m_ask) {
            p.text = std::string(m_ask) + " <" + currentValue(m_ask) + ">";
            return p;
        }
        switch (m_stage) {
        case Stage::Curve:
            p.text = m_rib ? "Open planar curve for the rib" : "Closed planar curve for the boss";
            p.pickCurve = true;
            break;
        case Stage::Solid:
            p.text = m_rib ? "Solid for the rib (click a face of it)" : "Solid for the boss (click a face of it)";
            p.pickFaces = true;
            break;
        case Stage::Confirm:
            p.text = m_rib ? "Press Enter to make the rib, or click on the side it grows to"
                           : "Press Enter to make the boss, or click on the side it grows to";
            break;
        }
        if (m_rib)
            p.options = {{"Thickness", number(m_ribOpt.thickness)},
                         {"Direction", m_ribOpt.direction == RibDirection::Normal ? "Normal" : "Plane"},
                         {"Offset", m_ribOpt.offset == RibOffset::Center ? "Center" : "Side"},
                         {"Flip", m_ribOpt.flip ? "Yes" : "No"}};
        else
            p.options = {{"Mode", m_boss.mode == BossMode::ToBoundary ? "ToBoundary" : "Distance"},
                         {"Distance", number(m_boss.distance)},
                         {"Draft", number(m_boss.draft)},
                         {"Flip", m_boss.flip ? "Yes" : "No"}};
        return p;
    }

    std::string currentValue(const std::string& ask) const
    {
        if (ask == "Thickness") return number(m_ribOpt.thickness);
        if (ask == "Distance") return number(m_boss.distance);
        if (ask == "Draft") return number(m_boss.draft);
        return {};
    }

    // A value typed for Thickness, Distance or Draft; why it was refused, or empty.
    std::string setValue(const std::string& ask, const std::string& text)
    {
        auto v = parseNumber(text);
        if (!v || !std::isfinite(*v)) return "Type a number.";
        if (ask == "Thickness") {
            if (!(*v > 0)) return "The thickness must be more than 0.";
            m_ribOpt.thickness = *v;
        } else if (ask == "Distance") {
            if (!(*v > 0)) return "The height must be more than 0.";
            m_boss.distance = *v;
            m_boss.mode = BossMode::Distance;
        } else if (ask == "Draft") {
            if (!(std::abs(*v) < 89)) return "The draft angle must be less than 89 degrees.";
            m_boss.draft = *v;
        }
        return {};
    }

    // An option typed (several may come at once, "Mode=Distance Draft=2"); "?" when the text is not an option.
    std::string option(CommandContext&, const std::string& text)
    {
        std::string rest = text, why;
        bool any = false;
        while (!rest.empty()) {
            const auto sp = rest.find(' ');
            const std::string word = rest.substr(0, sp);
            rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
            if (word.empty()) continue;
            const Typed t = splitOption(word);
            const std::string v = lower(t.value);
            if (m_rib) {
                if (is(t.name, "Thickness")) {
                    if (v.empty()) m_ask = "Thickness";
                    else why = setValue("Thickness", t.value);
                } else if (is(t.name, "Direction")) {
                    if (v.empty()) m_ribOpt.direction = m_ribOpt.direction == RibDirection::Normal ? RibDirection::Plane : RibDirection::Normal;
                    else m_ribOpt.direction = is(v, "Plane") ? RibDirection::Plane : RibDirection::Normal;
                } else if (is(t.name, "Offset")) {
                    if (v.empty()) m_ribOpt.offset = m_ribOpt.offset == RibOffset::Center ? RibOffset::Side : RibOffset::Center;
                    else m_ribOpt.offset = is(v, "Side") ? RibOffset::Side : RibOffset::Center;
                } else if (is(t.name, "Flip")) {
                    m_ribOpt.flip = v.empty() ? !m_ribOpt.flip : is(v, "Yes");
                } else {
                    return "?";
                }
            } else {
                if (is(t.name, "Mode")) {
                    if (v.empty()) m_boss.mode = m_boss.mode == BossMode::ToBoundary ? BossMode::Distance : BossMode::ToBoundary;
                    else m_boss.mode = is(v, "Distance") ? BossMode::Distance : BossMode::ToBoundary;
                } else if (t.name.size() >= 2 && is(t.name, "Distance")) {
                    if (v.empty()) m_ask = "Distance";
                    else why = setValue("Distance", t.value);
                } else if (t.name.size() >= 2 && is(t.name, "Draft")) {
                    if (v.empty()) m_ask = "Draft";
                    else why = setValue("Draft", t.value);
                } else if (is(t.name, "Flip")) {
                    m_boss.flip = v.empty() ? !m_boss.flip : is(v, "Yes");
                } else {
                    return "?";
                }
            }
            any = true;
        }
        return any ? why : "?";
    }

    // A point on the side the boss or rib grows to: flips the way when it lies against the way found.
    Step side(CommandContext& ctx, const ON_3dPoint& p)
    {
        const ON_Brep* b = brepOf(ctx, m_solid);
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!b || !c) return {Step::State::Cancelled, {}, {}};
        bool& flip = m_rib ? m_ribOpt.flip : m_boss.flip;
        const bool was = flip;
        flip = false;
        BossRibResult r = shape(ctx, *b, *c);
        flip = was;
        if (r.added) {
            const ON_3dPoint mid = r.added->BoundingBox().Center();
            const ON_3dPoint on = c->BoundingBox().Center();
            flip = (p - on) * (mid - on) < 0;
        }
        return cont(prompt());
    }

    BossRibResult shape(const CommandContext& ctx, const ON_Brep& b, const ON_Curve& c) const
    {
        const double tol = ctx.doc.absoluteTolerance();
        if (m_rib) return ribShape(b, c, m_ribOpt, ctx.cplane, tol);
        ON_3dVector dir = bossDirection(b, c, tol);
        if (dir.IsValid() && m_boss.flip) dir = -dir;
        return bossShape(b, c, dir, m_boss, tol);
    }

    Step make(CommandContext& ctx)
    {
        const ON_Brep* b = brepOf(ctx, m_solid);
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!b || !c) return {Step::State::Cancelled, {}, {}};
        const double tol = ctx.doc.absoluteTolerance();
        BossRibResult r = m_rib ? makeRib(*b, *c, m_ribOpt, ctx.cplane, tol) : makeBoss(*b, *c, m_boss, tol);
        if (m_rib) rememberedRib() = m_ribOpt;
        else rememberedBoss() = m_boss;
        if (!r.brep) return {Step::State::Cancelled, {}, r.why};
        ctx.doc.replace(m_solid, *r.brep);
        return {Step::State::Done, {}, m_rib ? "Rib made." : "Boss made."};
    }

    bool m_rib;
    BossOptions m_boss;
    RibOptions m_ribOpt;
    Stage m_stage = Stage::Curve;
    const char* m_ask = nullptr;
    ObjectId m_curve = 0, m_solid = 0;
};

// ---------------------------------------------------------------- MirrorHole

class MirrorHoleCommand : public Command {
public:
    const char* name() const override { return "MirrorHole"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        const double tol = ctx.doc.absoluteTolerance();
        if (m_stage == Stage::Hole) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const ON_Brep* b = (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge) ? brepOf(ctx, in.object) : nullptr;
            if (!b) return cont(prompt(), "Click the wall of a hole in a solid.");
            int face = in.part;
            if (in.kind == Input::Kind::Edge) {
                // An edge picked: the face of it that is a hole's wall.
                face = -1;
                if (in.part >= 0 && in.part < b->m_E.Count())
                    for (int i = 0; i < b->m_E[in.part].m_ti.Count(); ++i) {
                        const int f = b->m_T[b->m_E[in.part].m_ti[i]].FaceIndexOf();
                        std::string w;
                        if (holeEdgeOfFace(*b, f, tol, w) >= 0) face = f;
                    }
            }
            std::string why;
            if (holeEdgeOfFace(*b, face, tol, why) < 0) return cont(prompt(), why);
            m_object = in.object;
            m_face = face;
            m_stage = Stage::Start;
            return cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        if (in.kind == Input::Kind::Text) {
            const std::string t = lower(in.text);
            if (m_stage == Stage::Start && (t == "xaxis" || t == "x")) return finish(ctx, ctx.cplane.origin, ctx.cplane.xaxis);
            if (m_stage == Stage::Start && (t == "yaxis" || t == "y")) return finish(ctx, ctx.cplane.origin, ctx.cplane.yaxis);
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Type a point, XAxis or YAxis.");
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (!p) return cont(prompt());
        ctx.lastPoint = p;
        if (m_stage == Stage::Start) {
            m_from = *p;
            m_stage = Stage::End;
            return cont(prompt());
        }
        if (p->DistanceTo(m_from) <= tol) return cont(prompt(), "Pick a point away from the first.");
        return finish(ctx, m_from, *p - m_from);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::End && cursor.IsValid()) {
            pv.markers = {m_from};
            pv.guides = {{m_from, cursor}};
            (void)ctx;
        }
        return pv;
    }

private:
    enum class Stage { Hole, Start, End };

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Hole:
            p.text = "Wall of the hole to mirror";
            p.pickFaces = true;
            break;
        case Stage::Start:
            p.text = "Start of the mirror plane";
            p.options = {{"XAxis", ""}, {"YAxis", ""}};
            break;
        case Stage::End:
            p.text = "End of the mirror plane";
            p.orthoFrom = m_from;
            break;
        }
        return p;
    }

    // The plane through `at` holding `along` and the construction plane's normal.
    Step finish(CommandContext& ctx, const ON_3dPoint& at, ON_3dVector along)
    {
        const ON_Brep* b = brepOf(ctx, m_object);
        if (!b) return {Step::State::Cancelled, {}, {}};
        ON_3dVector n = ON_CrossProduct(along, ctx.cplane.zaxis);
        if (!n.Unitize()) return cont(prompt(), "The mirror line must not run along the construction plane's normal.");
        BossRibResult r = mirrorHole(*b, m_face, ON_Plane(at, n), ctx.doc.absoluteTolerance());
        if (!r.brep) return {Step::State::Cancelled, {}, r.why};
        ctx.doc.replace(m_object, *r.brep);
        return {Step::State::Done, {}, "Hole mirrored."};
    }

    Stage m_stage = Stage::Hole;
    ObjectId m_object = 0;
    int m_face = -1;
    ON_3dPoint m_from;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Boss", dn::BossRibCommand(false))
DN_COMMAND("Rib", dn::BossRibCommand(true))
DN_COMMAND("MirrorHole", dn::MirrorHoleCommand())

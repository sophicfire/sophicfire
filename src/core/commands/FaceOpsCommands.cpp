// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FaceOpsCommands.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/FaceOps.h"
#include "core/FilletDrag.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

// Kept while the program runs (docs/commands/offset_draft_thicken.md, decision 3).
double s_distance = 1;
double s_angle = 5;  // degrees
double s_thickness = 1;
int s_side = 1;
std::atomic<bool> s_background{false};

constexpr double kDragStep = 0.1;
constexpr double kAngleStep = 0.5;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string fixed(double v, int decimals = 2)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

double snapTo(double v, double step) { return step > 0 ? std::round(v / step) * step : v; }

const char* sideName(int side) { return side > 0 ? "Out" : side < 0 ? "In" : "Both"; }

// The edges round a face, to call it out.
void faceCurves(const ON_Brep& b, int face, std::vector<std::shared_ptr<const ON_Curve>>& out)
{
    if (face < 0 || face >= b.m_F.Count()) return;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t || t->m_ei < 0) continue;
            if (ON_Curve* c = b.m_E[t->m_ei].DuplicateCurve()) out.push_back(std::shared_ptr<const ON_Curve>(c));
        }
    }
}

}  // namespace

void FaceOpCommand::setBackground(bool on) { s_background = on; }

FaceOpCommand::~FaceOpCommand() { m_pending.reset(); }

double& FaceOpCommand::value() const
{
    return m_kind == Kind::Offset ? s_distance : m_kind == Kind::Draft ? s_angle : s_thickness;
}

std::string FaceOpCommand::valueText(double v) const
{
    if (m_kind == Kind::Draft) return fixed(v, 1) + "°";
    return (m_kind == Kind::Thicken ? "T " : "D ") + fixed(v);
}

const ON_Brep* FaceOpCommand::brep(const CommandContext& ctx) const
{
    const Object* o = m_object ? ctx.doc.find(m_object) : nullptr;
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

Prompt FaceOpCommand::prompt() const
{
    Prompt p;
    const std::string v = number(value());
    const char* valueName = m_kind == Kind::Offset ? "Distance" : m_kind == Kind::Draft ? "Angle" : "Thickness";
    if (m_asking) {
        p.text = m_kind == Kind::Offset ? tr("Offset distance <%1>", v)
                 : m_kind == Kind::Draft ? tr("Draft angle in degrees <%1>", v)
                                         : tr("Thickness <%1>", v);
        return p;
    }
    switch (m_stage) {
    case Stage::Pick:
        if (m_kind == Kind::Thicken) {
            p.text = tr("Surface, open polysurface or SubD to thicken. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD;  // SubD: batch 30C (OffsetSubD Solid=Yes)
            p.options = {{valueName, v}, {"Side", sideName(s_side)}};
            return p;
        }
        if (m_kind == Kind::Offset)
            p.text = m_faces.empty() ? tr("Faces of a solid to offset")
                                     : tr("More faces (a face again takes it out), drag the arrow or type a distance (negative: "
                                          "inwards). Press Enter to offset");
        else
            p.text = m_faces.empty() ? tr("Faces of a solid to draft")
                                     : tr("More faces to draft (a face again takes it out). Press Enter when done");
        p.pickFaces = true;
        p.options = {{valueName, v}};
        break;
    case Stage::Neutral:
        p.text = tr("Neutral face (the drafted faces turn about where they meet it), or Enter for the construction plane");
        p.pickFaces = true;
        p.options = {{valueName, v}};
        return p;
    case Stage::Value:
        p.text = m_kind == Kind::Draft ? tr("Drag the arrow or type an angle in degrees. Press Enter to draft")
                                       : tr("Drag the arrow or type a thickness. Press Enter to thicken");
        p.options = {{valueName, v}};
        if (m_kind == Kind::Thicken) {
            p.options.push_back({"Side", sideName(s_side)});
            p.tabTyped = "Side";
        }
        break;
    }
    if (live() && m_base.IsValid() && !m_dir.IsZero()) {
        Prompt::DragHandle h{m_base, m_base + handleLength(value()) * m_dir, m_dir, {m_object}};
        p.dragHandle = std::move(h);
    }
    return p;
}

bool& offsetSubDSolid();  // SubDEditCommands.cpp: OffsetSubD's remembered Solid

namespace {

bool subdSelected(const CommandContext& ctx)
{
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_SubD::Cast(o->geometry.get())) return true;
    return false;
}


}  // namespace

Step FaceOpCommand::toSubD(CommandContext& ctx)
{
    m_subd = createCommand("OffsetSubD");
    if (!m_subd) return {Step::State::Cancelled, {}, tr("OffsetSubD is not in this build: SubD objects cannot be thickened.")};
    m_subdSolidWas = offsetSubDSolid();
    Step s = m_subd->start(ctx, "");
    if (s.state == Step::State::Continue) s = m_subd->input(ctx, Input::typed("Solid=Yes"));
    if (s.state == Step::State::Continue) s = m_subd->input(ctx, Input::typed("Distance=" + number(s_side < 0 ? -s_thickness : s_thickness)));
    const std::string way = tr("Thicken hands a SubD to OffsetSubD Solid=Yes (a closed shell; Thickness is its distance, Side=In goes inward)");
    if (s.state == Step::State::Continue && s_side == 0) return fromSubD(s, way + tr(". Side=Both is not offered for SubD: it goes out"));
    return fromSubD(s, way);
}

Step FaceOpCommand::fromSubD(Step s, const std::string& first) const
{
    if (s.state != Step::State::Continue) offsetSubDSolid() = m_subdSolidWas;  // OffsetSubD's own runs as before
    if (s.state == Step::State::Continue) {
        s.prompt.text = tr("Thicken (OffsetSubD Solid=Yes): %1", s.prompt.text);
        s.prompt.options.insert(s.prompt.options.begin(), {"Side", s_side < 0 ? "In" : "Out"});
    } else {
        s.message = s.message.empty() ? tr("Thicken used OffsetSubD Solid=Yes: nothing was made.")
                                      : tr("Thicken used OffsetSubD Solid=Yes: %1", s.message);
    }
    if (!first.empty() && s.state == Step::State::Continue) s.message = first + (s.message.empty() ? "." : ". " + s.message);
    return s;
}

Step FaceOpCommand::subdInput(CommandContext& ctx, const Input& in)
{
    // Thicken's words turned into OffsetSubD's: Thickness is the distance, Side the sign.
    if (in.kind == Input::Kind::Text) {
        std::string text = in.text;
        const size_t eq = text.find('=');
        const std::string key = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (isOption(key, "Side")) {
            if (value.empty()) s_side = s_side < 0 ? 1 : -1;
            else s_side = isOption(value, "In") ? -1 : 1;
            return fromSubD(m_subd->input(ctx, Input::typed("Distance=" + number(s_side < 0 ? -s_thickness : s_thickness))));
        }
        if (eq != std::string::npos && isOption(key, "Thickness")) text = "Distance=" + value;
        std::string number_ = eq == std::string::npos ? text : text.substr(text.find('=') + 1);
        if (auto v = parseNumber(number_)) {
            s_thickness = std::abs(*v);
            const std::string d = number(s_side < 0 ? -s_thickness : s_thickness);
            text = eq == std::string::npos ? d : "Distance=" + d;
        }
        return fromSubD(m_subd->input(ctx, Input::typed(text)));
    }
    return fromSubD(m_subd->input(ctx, in));
}

Step FaceOpCommand::start(CommandContext& ctx, const std::string&)
{
    if (m_kind == Kind::Thicken) {
        // An open surface or polysurface selected before the command is the one thickened.
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (b && !b->IsSolid()) {
                if (!faceOpsAvailable()) return {Step::State::Cancelled, {}, faceOpsMissing(name())};
                m_object = id;
                return toValue(ctx);
            }
        }
        if (subdSelected(ctx)) return toSubD(ctx);  // batch 30C
        if (!faceOpsAvailable()) return {Step::State::Cancelled, {}, faceOpsMissing(name())};
        return cont(prompt());
    }
    if (!faceOpsAvailable()) return {Step::State::Cancelled, {}, faceOpsMissing(name())};
    // Card 37B: faces picked before the command (select_parts, Ctrl+Shift click) are its first faces, as a box over them.
    const auto picked = ctx.doc.faceParts();
    ctx.doc.clearSelection();
    if (!picked.empty()) {
        std::vector<std::pair<std::uint64_t, int>> parts;
        for (const auto& [id, f] : picked) parts.push_back({std::uint64_t(id), f});
        return input(ctx, Input::pickedFaces(parts));
    }
    return cont(prompt());
}

void FaceOpCommand::toggleFace(int face)
{
    auto it = std::find(m_faces.begin(), m_faces.end(), face);
    if (it != m_faces.end()) m_faces.erase(it);
    else m_faces.push_back(face);
    if (m_faces.empty()) m_object = 0;
}

double FaceOpCommand::handleLength(double v) const
{
    switch (m_kind) {
    case Kind::Offset: return v;
    case Kind::Draft: {
        // A stem as long as a third of the height (at least 1), then the face's lean at its middle.
        const double h = std::abs(m_h) > 1e-9 ? std::abs(m_h) : 1.0;
        const double stem = std::max(h / 3, 1.0);
        return stem + h * std::tan(v * ON_PI / 180);
    }
    case Kind::Thicken: return s_side == 0 ? v / 2 : v;
    }
    return v;
}

double FaceOpCommand::valueAt(double along) const
{
    switch (m_kind) {
    case Kind::Offset: return m_grabValue + along - m_grabAlong;
    case Kind::Draft: {
        const double h = std::abs(m_h) > 1e-9 ? std::abs(m_h) : 1.0;
        const double stem = std::max(h / 3, 1.0);
        const double a = std::atan((along - stem) / h) * 180 / ON_PI;
        return std::clamp(a, -85.0, 85.0);
    }
    case Kind::Thicken: return m_grabValue + (along - m_grabAlong) * (s_side == 0 ? 2 : 1);
    }
    return m_grabValue;
}

void FaceOpCommand::updateHandle(const CommandContext& ctx)
{
    m_base = ON_3dPoint::UnsetPoint;
    m_dir = ON_3dVector::ZeroVector;
    const ON_Brep* b = brep(ctx);
    if (!b) return;
    const int face = m_kind == Kind::Thicken ? 0 : m_faces.empty() ? -1 : m_faces.front();
    if (face < 0 || face >= b->m_F.Count()) return;
    const FacePoint fp = faceMiddleNormal(*b, face);
    m_base = fp.point;
    switch (m_kind) {
    case Kind::Offset: m_dir = fp.normal; break;
    case Kind::Draft: {
        // Into the solid: a positive angle leans the face in, away from the neutral plane.
        m_dir = -fp.normal;
        m_h = (fp.point - m_neutral.origin) * m_pull;
        break;
    }
    case Kind::Thicken: m_dir = (s_side < 0 ? -fp.normal : fp.normal) * double(thicknessSideFlip(*b)); break;  // card 58G: by the shape's outside
    }
}

FaceOpCommand::Outcome FaceOpCommand::compute(const Request& r)
{
    const auto t0 = std::chrono::steady_clock::now();
    Outcome o;
    o.value = r.value;
    MoveFacesResult m;
    if (!r.brep) m.why = tr("Nothing to work on.");
    else if (r.kind == Kind::Offset) m = offsetFacesBy(*r.brep, r.faces, r.value, r.tol);
    else if (r.kind == Kind::Draft) m = draftFaces(*r.brep, r.faces, r.pull, r.neutral, r.value * ON_PI / 180, r.tol);
    else m = thickenBrep(*r.brep, r.value, r.side, r.tol);
    if (m.brep) o.result = std::shared_ptr<const ON_Brep>(m.brep.release());
    o.why = m.why;
    o.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return o;
}

void FaceOpCommand::adopt(Outcome o) const
{
    m_haveOutcome = true;
    m_lastMs = o.ms;
    m_bad = !o.result;
    m_lastWhy = o.why;
    // A value that cannot be made keeps the last preview that could.
    if (o.result) m_result = std::move(o.result);
}

void FaceOpCommand::wait() const
{
    while (m_running) {
        Outcome o = m_running->get();
        m_running.reset();
        adopt(std::move(o));
        if (m_pending) {
            m_running = std::async(std::launch::async, &FaceOpCommand::compute, std::move(*m_pending));
            m_pending.reset();
        }
    }
}

bool FaceOpCommand::poll(std::string& message)
{
    if (m_subd) return m_subd->poll(message);
    if (!m_running || m_running->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    Outcome o = m_running->get();
    m_running.reset();
    adopt(std::move(o));
    if (m_pending) {
        m_running = std::async(std::launch::async, &FaceOpCommand::compute, std::move(*m_pending));
        m_pending.reset();
    } else if (m_sayWhenDone) {
        message = m_bad ? m_lastWhy : std::string();
        m_sayWhenDone = false;
    }
    return true;
}

std::string FaceOpCommand::refresh(CommandContext& ctx, bool say)
{
    const Object* o = m_object ? ctx.doc.find(m_object) : nullptr;
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!live() || !b) {
        m_pending.reset();
        m_result.reset();
        m_bad = false;
        m_haveOutcome = false;
        return {};
    }
    Request r;
    r.kind = m_kind;
    r.brep = std::shared_ptr<const ON_Brep>(o->geometry, b);
    r.faces = m_faces;
    r.value = value();
    r.side = s_side;
    r.pull = m_pull;
    r.neutral = m_neutral;
    r.tol = ctx.doc.absoluteTolerance();
    if (s_background) {
        m_sayWhenDone = say;
        if (m_running) m_pending = std::move(r);
        else m_running = std::async(std::launch::async, &FaceOpCommand::compute, std::move(r));
        return {};
    }
    wait();
    adopt(compute(r));
    return say && m_bad ? m_lastWhy : std::string();
}

Step FaceOpCommand::toValue(CommandContext& ctx)
{
    m_stage = Stage::Value;
    updateHandle(ctx);
    return cont(prompt(), refresh(ctx, true));
}

Step FaceOpCommand::apply(CommandContext& ctx)
{
    wait();
    if (m_bad || !m_result) {
        const std::string v = valueText(value());
        return cont(prompt(), m_kind == Kind::Offset ? tr("Cannot offset the faces with %1: %2", v, m_lastWhy)
                              : m_kind == Kind::Draft ? tr("Cannot draft the faces with %1: %2", v, m_lastWhy)
                                                      : tr("Cannot thicken it with %1: %2", v, m_lastWhy));
    }
    if (m_kind == Kind::Offset) {
        PartHint hint;  // card 60A: the offset faces' names follow them
        for (int f : m_faces) hint.offset[f] = value();
        ctx.doc.notePartHint(m_object, hint);
    }
    if (!ctx.doc.replace(m_object, *m_result)) return {Step::State::Cancelled, {}, {}};
    ctx.doc.setSelection({m_object});
    std::string msg;
    const size_t n = m_faces.size();
    switch (m_kind) {
    case Kind::Offset: msg = n == 1 ? tr("1 face offset by %1.", fixed(value())) : tr("%1 faces offset by %2.", n, fixed(value())); break;
    case Kind::Draft: msg = n == 1 ? tr("1 face drafted %1°.", fixed(value(), 1)) : tr("%1 faces drafted %2°.", n, fixed(value(), 1)); break;
    case Kind::Thicken: msg = tr("Thickened %1 (%2) into a closed solid.", fixed(value()), sideName(s_side)); break;
    }
    return {Step::State::Done, {}, msg + " " + tr("Kernel: OCCT.")};
}

Step FaceOpCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_subd) return subdInput(ctx, in);  // batch 30C: a SubD, thickened by OffsetSubD
    if (in.kind == Input::Kind::Escape) {
        if (m_asking) {
            m_asking = false;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    const double tol = ctx.doc.absoluteTolerance();
    // A value typed after its option's name, or a number alone at any stage: the distance, angle or thickness.
    if (in.kind == Input::Kind::Text || (m_asking && in.kind == Input::Kind::Enter)) {
        const bool wasAsking = m_asking;
        m_asking = false;
        if (in.kind == Input::Kind::Enter) return cont(prompt());
        if (auto v = parseNumber(in.text)) {
            if (m_kind == Kind::Thicken && !(*v > tol)) return cont(prompt(), tr("The thickness must be a positive number."));
            if (m_kind == Kind::Offset && std::abs(*v) <= tol) return cont(prompt(), tr("The distance must not be 0."));
            if (m_kind == Kind::Draft && !(std::abs(*v) > 1e-6 && std::abs(*v) < 89.9))
                return cont(prompt(), tr("The angle must be between -90 and 90 degrees, not 0."));
            value() = *v;
            return cont(prompt(), refresh(ctx, true));
        }
        if (wasAsking) return cont(prompt(), tr("Type a number."));
        const char* valueName = m_kind == Kind::Offset ? "Distance" : m_kind == Kind::Draft ? "Angle" : "Thickness";
        if (isOption(in.text, valueName)) {
            m_asking = true;
            return cont(prompt());
        }
        if (m_kind == Kind::Thicken && isOption(in.text, "Side")) {
            s_side = s_side > 0 ? -1 : s_side < 0 ? 0 : 1;
            if (m_stage == Stage::Value) updateHandle(ctx);
            return cont(prompt(), refresh(ctx, true));
        }
        return cont(prompt(), tr("Type a number, or an option's name."));
    }
    if (in.kind == Input::Kind::Drag && live() && m_base.IsValid()) {
        // The arrow dragged: the value follows along its line, in steps (Option held: none).
        const bool free = ctx.held() & CommandContext::HeldOption;
        const EdgeHandle eh{m_base, m_dir, true};
        const double along = ctx.cursorRay ? alongHandle(eh, *ctx.cursorRay) : 0;
        if (in.part == 0) {
            m_dragging = true;
            m_grabAlong = along;
            m_grabValue = value();
            return cont(prompt());
        }
        if (!m_dragging || !ctx.cursorRay) return cont(prompt());
        double v = valueAt(along);
        if (m_kind == Kind::Draft) {
            v = snapTo(v, free ? 0 : kAngleStep);
            if (std::abs(v) < 1e-6) v = free ? 1e-3 : kAngleStep;
        } else {
            const double grid = ctx.gridSnapStep();
            const double step = free ? 0 : grid > 0 ? grid : kDragStep;
            v = snapTo(v, step);
            const double least = std::max(step, 10 * tol);
            if (m_kind == Kind::Thicken) v = std::max(v, least);
            else if (std::abs(v) < least) v = v < 0 ? -least : least;
        }
        const bool changed = std::abs(v - value()) > 1e-12;
        value() = v;
        if (in.part == 2) {
            m_dragging = false;
            if (changed || !m_haveOutcome) return cont(prompt(), refresh(ctx, true));
            if (m_running || m_pending) {
                m_sayWhenDone = true;
                return cont(prompt());
            }
            return cont(prompt(), m_bad ? m_lastWhy : std::string());
        }
        if (changed) refresh(ctx, false);
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::Pick:
        if (m_kind == Kind::Thicken) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), tr("Select a surface or an open polysurface, then press Enter."));
            for (ObjectId id : ctx.doc.selected()) {
                const Object* o = ctx.doc.find(id);
                const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
                if (!b) continue;
                if (b->IsSolid()) return cont(prompt(), tr("It is already a closed solid (Shell hollows a solid)."));
                m_object = id;
                ctx.doc.clearSelection();
                return toValue(ctx);
            }
            if (subdSelected(ctx)) return toSubD(ctx);  // batch 30C
            if (!ctx.doc.selected().empty())
                return {Step::State::Cancelled, {}, tr("Thicken takes a surface, an open polysurface or a SubD; nothing of those was selected.")};
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
            if (m_kind == Kind::Offset) return apply(ctx);
            m_stage = Stage::Neutral;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) {
            std::vector<std::pair<std::uint64_t, int>> parts = in.parts;
            if (in.kind == Input::Kind::Face) parts = {{in.object, in.part}};
            std::string note;
            for (const auto& [id, face] : parts) {
                const Object* o = ctx.doc.find(id);
                const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
                if (!b || face < 0 || face >= b->m_F.Count()) continue;
                if (!b->IsSolid()) {
                    note = tr("%1 works on faces of closed solids.", name());
                    continue;
                }
                if (m_object && id != m_object) {
                    note = tr("The faces must be of the same solid.");
                    continue;
                }
                m_object = id;
                if (in.kind == Input::Kind::Faces) {
                    if (std::find(m_faces.begin(), m_faces.end(), face) == m_faces.end()) m_faces.push_back(face);
                } else {
                    toggleFace(face);
                }
            }
            updateHandle(ctx);
            if (m_kind == Kind::Offset) {
                const std::string said = refresh(ctx, true);
                return cont(prompt(), note.empty() ? said : note);
            }
            return cont(prompt(), note);
        }
        return cont(prompt(), tr("Click faces of a solid (or drag a box over them), then press Enter."));
    case Stage::Neutral: {
        const ON_Brep* b = brep(ctx);
        if (!b) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            // The construction plane; the part drawn out along its Z.
            m_neutral = ctx.cplane;
            m_pull = ctx.cplane.zaxis;
            m_neutralFace = -1;
            return toValue(ctx);
        }
        if (in.kind == Input::Kind::Face) {
            if (in.object != m_object || in.part < 0 || in.part >= b->m_F.Count())
                return cont(prompt(), tr("Click a flat face of the same solid, or press Enter for the construction plane."));
            const ON_BrepFace& f = b->m_F[in.part];
            ON_Plane pl;
            if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, std::max(tol, 1e-6)))
                return cont(prompt(), tr("The neutral face must be flat."));
            if (std::find(m_faces.begin(), m_faces.end(), in.part) != m_faces.end())
                return cont(prompt(), tr("The neutral face cannot be one of the faces drafted."));
            if (f.m_bRev) pl.Flip();
            // The part is drawn out of the mould away from the neutral face: into the solid.
            m_neutral = pl;
            m_pull = -pl.zaxis;
            m_neutralFace = in.part;
            return toValue(ctx);
        }
        return cont(prompt());
    }
    case Stage::Value:
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        return cont(prompt());
    }
    return cont(prompt());
}

Preview FaceOpCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_subd) return m_subd->preview(ctx, cursor);
    Preview pv;
    const ON_Brep* b = brep(ctx);
    if (!b) return pv;
    if (live() && m_result) {
        for (auto& piece : wireframe(*m_result)) pv.shapes.push_back(std::move(piece));
        pv.quiet.push_back(m_object);
    }
    PreviewMarks chosen, neutral;
    chosen.color = ON_Color(31, 111, 235);
    chosen.width = 2.4f;
    neutral.color = ON_Color(30, 158, 90);
    neutral.width = 2.4f;
    for (int f : m_faces) faceCurves(*b, f, chosen.curves);
    if (m_kind == Kind::Draft && m_neutralFace >= 0) faceCurves(*b, m_neutralFace, neutral.curves);
    if (!chosen.curves.empty()) pv.marks.push_back(std::move(chosen));
    if (!neutral.curves.empty()) pv.marks.push_back(std::move(neutral));
    if (live() && m_base.IsValid() && !m_dir.IsZero()) {
        Preview::Handle h;
        h.base = m_base;
        h.tip = m_base + handleLength(value()) * m_dir;
        h.text = valueText(value());
        if (m_kind == Kind::Thicken) h.text += std::string(" ") + sideName(s_side);
        h.bad = m_bad;
        pv.handle = h;
        pv.readout = h.text + "  OCCT" + (m_running ? std::string("  …") : m_haveOutcome ? "  " + fixed(m_lastMs) + " ms" : std::string());
    }
    return pv;
}

}  // namespace dn

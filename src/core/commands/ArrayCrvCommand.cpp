// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ArrayCrvCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Modifiers.h"  // card 62B: copies carry the modifier stack (Reference=Yes: shared)
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
const char* orientName(ArrayOrient o)
{
    switch (o) {
    case ArrayOrient::Freeform: return "Freeform";
    case ArrayOrient::Roadlike: return "Roadlike";
    case ArrayOrient::None: return "None";
    }
    return "";
}

int s_count = 5;  // kept while the program runs (docs/commands/array_crv.md, item 3)
constexpr int kMaxCount = 10000;
constexpr int kMaxPreviewCopies = 400;

double lengthOf(const ON_Curve& c) { return arcLength(c, c.Domain().Min(), c.Domain().Max()); }

}  // namespace

Prompt ArrayCrvCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to array. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Path:
        p.text = "Select path curve: click near the end to start from";
        p.pickCurve = true;
        return p;
    case Stage::Value: p.text = "New value for " + m_pending; return p;
    case Stage::Confirm:
        p.text = m_distance > 0 ? "Distance between items <" + num(m_distance) + ">. Press Enter to accept"
                                : "Number of items <" + std::to_string(m_count) + ">. Press Enter to accept";
        break;
    }
    if (m_distance > 0) p.options.push_back({"Distance", num(m_distance)});
    else p.options.push_back({"Items", std::to_string(m_count)});
    p.options.push_back({m_distance > 0 ? "Items" : "Distance", ""});
    p.options.push_back({"Orientation", orientName(m_orient)});
    p.options.push_back({"AlignStart", m_alignStart ? "Yes" : "No"});  // batch 33C
    p.options.push_back({"Reference", m_reference ? "Yes" : "No"});    // card 62B (not remembered)
    return p;
}

Step ArrayCrvCommand::start(CommandContext& ctx, const std::string&)
{
    m_count = s_count;
    m_plane = ctx.cplane;
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Path;
    return cont();
}

std::vector<ON_Xform> ArrayCrvCommand::transforms() const
{
    if (!m_path) return {};
    const std::vector<double> at = arrayStations(lengthOf(*m_path), m_path->IsClosed(), m_count, m_distance);
    if (at.size() < 2) return {};
    std::vector<ON_Xform> xf = arrayAlongCurve(*m_path, m_fromEnd, at, m_orient, m_plane);
    if (!xf.empty()) xf.erase(xf.begin());  // the first is where the original already is
    const ON_Xform turn = startTurn();
    for (ON_Xform& x : xf) x = x * turn;  // batch 33C: turned to the curve first
    return xf;
}

ON_Xform ArrayCrvCommand::startTurn() const
{
    if (!m_alignStart || !m_path) return ON_Xform::IdentityTransformation;
    const ON_Interval d = m_path->Domain();
    const ON_3dPoint at = m_fromEnd ? m_path->PointAtEnd() : m_path->PointAtStart();
    ON_3dVector t = m_path->TangentAt(m_fromEnd ? d.Max() : d.Min());
    if (m_fromEnd) t = -t;
    ON_3dVector x = m_plane.xaxis;
    if (m_orient != ArrayOrient::Freeform) {  // turned in the CPlane only (Roadlike keeps the copies upright)
        t -= (t * m_plane.zaxis) * m_plane.zaxis;
        if (!t.Unitize()) return ON_Xform::IdentityTransformation;
        const double angle = std::atan2(ON_CrossProduct(x, t) * m_plane.zaxis, x * t);
        ON_Xform r;
        r.Rotation(angle, m_plane.zaxis, at);
        return r;
    }
    if (!t.Unitize() || !x.Unitize()) return ON_Xform::IdentityTransformation;
    if ((x - t).Length() < 1e-12) return ON_Xform::IdentityTransformation;
    ON_Xform r;
    if ((x + t).Length() < 1e-12) r.Rotation(ON_PI, m_plane.zaxis, at);
    else r.Rotation(x, t, at);
    return r;
}

Step ArrayCrvCommand::make(CommandContext& ctx)
{
    const std::vector<ON_Xform> xfs = transforms();
    if (xfs.empty()) return cont("The curve is too short for two items at this distance.");
    std::vector<ObjectId> all = m_objects;
    std::size_t made = 0;
    // Batch 33C: AlignStart: the originals turned to the curve's start first (the copies follow from them as turned).
    const ON_Xform turn = startTurn();
    const bool turning = !turn.IsIdentity();
    std::map<std::size_t, std::vector<std::pair<ObjectId, ObjectId>>> instances;  // copy k of a group is a group
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const int layer = o->layer;
        const ON_Plane frame0 = o->frame;
        for (std::size_t k = 0; k < xfs.size(); ++k) {
            auto g = transformedTarget(ctx.doc, id, xfs[k]);
            if (!g) continue;
            const ON_Plane frame = transformedFrame(frame0, xfs[k]);
            if (ObjectId c = ctx.doc.add(*g, layer, &frame)) {
                carryStack(ctx.doc, id, c, xfs[k], m_reference);  // card 62B: its own stack, or shared (Reference=Yes)
                all.push_back(c);
                instances[k].push_back({id, c});
                ++made;
            }
        }
    }
    if (turning)
        for (ObjectId id : m_objects)
            if (auto g = transformedTarget(ctx.doc, id, turn)) ctx.doc.replace(id, *g, &turn);  // a turn (a stack goes along)
    for (const auto& [k, pairs] : instances) ctx.doc.copyGroups(pairs);
    ctx.doc.setSelection(all);
    return {Step::State::Done, {}, std::to_string(made) + (made == 1 ? " copy" : " copies") + " made."};
}

Step ArrayCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Enter) return cont("Select objects in a viewport, then press Enter.");
        m_objects = ctx.doc.selected();
        if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
        m_plane = ctx.cplane;
        m_stage = Stage::Path;
        return cont();
    case Stage::Path: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const Object* o = ctx.doc.find(in.object);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont("Pick a curve.");
        if (!(lengthOf(*c) > ctx.doc.absoluteTolerance())) return cont("This curve has no length.");
        m_path.reset(c->DuplicateCurve());
        m_fromEnd = !c->IsClosed() && in.point.IsValid() && in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
        m_stage = Stage::Confirm;
        return cont();
    }
    case Stage::Value: {
        // Back to the main prompt whatever comes: a refused value is simply typed again there.
        m_stage = Stage::Confirm;
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n) return in.kind == Input::Kind::Text ? input(ctx, in) : cont("Type a number.");
        if (m_pending == "Items") {
            if (std::abs(*n - std::round(*n)) > 1e-9 || *n < 2 || *n > kMaxCount)
                return cont("Type a whole number from 2 to " + std::to_string(kMaxCount) + ".");
            m_count = int(std::lround(*n));
            s_count = m_count;
            m_distance = 0;
        } else {
            if (!(*n > ctx.doc.absoluteTolerance())) return cont("The distance must be more than 0.");
            m_distance = *n;
        }
        return cont();
    }
    case Stage::Confirm:
        break;
    }
    if (in.kind == Input::Kind::Enter) return make(ctx);
    if (in.kind != Input::Kind::Text) return cont("Press Enter to accept, or choose an option.");
    if (lower(in.text).size() >= 3 && isOption(in.text, "Reference")) {  // card 62B
        m_reference = !m_reference;
        return cont();
    }
    if (isOption(in.text, "Orientation")) {
        m_orient = m_orient == ArrayOrient::Freeform ? ArrayOrient::Roadlike
                 : m_orient == ArrayOrient::Roadlike ? ArrayOrient::None : ArrayOrient::Freeform;
        return cont();
    }
    if (isOption(in.text, "AlignStart")) {  // batch 33C
        m_alignStart = !m_alignStart;
        return cont();
    }
    for (const char* o : {"Freeform", "Roadlike", "None"})
        if (lower(in.text) == lower(o)) {  // typed straight in
            m_orient = std::string(o) == "Freeform" ? ArrayOrient::Freeform : std::string(o) == "Roadlike" ? ArrayOrient::Roadlike : ArrayOrient::None;
            return cont();
        }
    if (isOption(in.text, "Items") || isOption(in.text, "Distance")) {
        m_pending = isOption(in.text, "Items") ? "Items" : "Distance";
        m_stage = Stage::Value;
        return cont();
    }
    // A number at the prompt: the count, or the distance when spacing by distance; taken, it makes the array at
    // once (batch 28B, as ArrayLinear and ArrayPolar). Set Orientation first; Items= / Distance= only set the value.
    if (const auto n = parseNumber(in.text)) {
        m_pending = m_distance > 0 ? "Distance" : "Items";
        m_stage = Stage::Value;
        const Step s = input(ctx, in);
        if (!s.message.empty()) return s;  // refused: still asking
        return make(ctx);
    }
    return cont("Unknown option.");
}

Preview ArrayCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Confirm && m_stage != Stage::Value) return pv;
    int drawn = 0;
    const std::vector<ON_Xform> xfs = transforms();
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        for (const ON_Xform& xf : xfs) {
            if (++drawn > kMaxPreviewCopies) return pv;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            if (!g || !g->Transform(xf)) continue;
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        }
    }
    return pv;
}

}  // namespace dn

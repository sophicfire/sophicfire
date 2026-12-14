// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75E (docs/commands/sketch_1001_windows_roofs.md, "SketchRoof"): a roof over any level outline, picked as a Sketch
// face (holes are courtyards), a closed run of Sketch lines or a closed curve. Seven types from the straight-skeleton
// roofs (arch/Roof.h). After the pick, clicks on the outline's edges make them gables or take them back (the types with
// gables); Enter builds it. SketchHipRoof is the same command with the type fixed to Hip.

#include "core/Tr.h"
#include "core/commands/Sketch1001Common.h"

namespace dn {
namespace {

using namespace s1001cmd;
using s1001::RoofType;

const std::vector<std::string>& typeWords()
{
    static const std::vector<std::string> w{"Hip", "Gable", "Shed", "HipAndGable", "HalfHip", "FlatTop", "Mansard"};
    return w;
}
const char* typeText(RoofType t)
{
    switch (t) {
    case RoofType::Hip: return "Hip roof";
    case RoofType::Gable: return "Gable roof";
    case RoofType::Shed: return "Shed roof";
    case RoofType::HipAndGable: return "Hip-and-gable roof";
    case RoofType::HalfHip: return "Half-hip roof";
    case RoofType::FlatTop: return "Flat-topped hip roof";
    case RoofType::Mansard: return "Mansard roof";
    }
    return "Roof";
}

class SketchRoofCommand : public Command {
public:
    SketchRoofCommand(const char* name, bool hipOnly) : m_name(name), m_hipOnly(hipOnly)
    {
        if (!hipOnly) m_opt.choice("Type", typeWords(), 0);
        m_opt.angle("Pitch", 30);
        if (!hipOnly) m_opt.angle("LowerPitch", 70);
        m_opt.length("Overhang", 500);
        if (!hipOnly) m_opt.length("Fascia", 0).length("RidgeLimit", 0).choice("Gables", {"Auto", "Picked"}, 0);
    }
    const char* name() const override { return m_name; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt.begin(m_name, ctx.doc);
        m_loops.clear(), m_gables.clear(), m_cacheKey.clear();
        std::string err;
        if (!args.empty() && !m_opt.apply(args, err)) return cancelled(err);
        // A closed curve chosen first is the outline.
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && !isSketchObject(*o) && ON_Curve::Cast(o->geometry.get())) {
                Input in;
                in.kind = Input::Kind::Curve, in.object = id;
                // Card 77G: options typed with the name come next: no message from the defaults (it read as the answer).
                if (outlineFrom(ctx, in, err)) return cont(prompt(), ctx.optionsWaiting ? std::string() : result(ctx).message);
            }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (std::string err; m_opt.takeAsk(in, err)) {
            m_cacheKey.clear();
            return cont(prompt(), !err.empty() ? err : m_loops.empty() ? std::string() : result(ctx).message);
        }
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (m_loops.empty()) return cancelled();
            return commit(ctx);
        }
        if (in.kind == Input::Kind::Text && m_opt.isOption(in.text)) {
            std::string err;
            const int typeBefore = type();
            if (!m_opt.apply(in.text, err)) return cont(prompt(), err);
            if (type() != typeBefore && !picked()) m_gables.clear();
            m_cacheKey.clear();
            return cont(prompt(), m_loops.empty() || ctx.optionsWaiting ? std::string() : result(ctx).message);  // card 77G
        }
        // With an outline: a click near one of its edges makes it a gable or not (a typed point too). Card 58G (item 8):
        // an object given by id (MCP object=) is no click: it is the outline (again), and the gables stay Auto.
        const bool wholeObject = in.kind == Input::Kind::Curve && in.part == Input::kWholeObject;
        if (!m_loops.empty() && in.kind != Input::Kind::Face && !wholeObject) {
            const std::optional<ON_3dPoint> at = pointFrom(ctx, in);
            const int e = at ? nearestEdge(*at) : -1;
            if (e >= 0 && s1001::roofTypeHasGables(RoofType(type()))) {
                toggle(e);
                m_cacheKey.clear();
                return cont(prompt(), result(ctx).message);
            }
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Text)
                return cont(prompt(), s1001::roofTypeHasGables(RoofType(type())) ? "Click nearer an edge of the outline."
                                                                                    : "This roof type has no gables (Gable, HipAndGable and HalfHip have).");
        }
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve) {
            std::string err;
            if (!outlineFrom(ctx, in, err)) return cont(prompt(), err);
            return cont(prompt(), result(ctx).message);
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_loops.empty()) return pv;
        const auto& r = result(ctx);
        addWires(pv, m_model);
        pv.highlight = true;
        pv.readout = r.message;
        if (s1001::roofTypeHasGables(RoofType(type()))) {
            PreviewMarks mk;
            for (int e : shownGables()) {
                ON_3dPoint a, b;
                if (!edgeEnds(e, a, b)) continue;
                mk.curves.push_back(std::make_shared<ON_LineCurve>(a, b));
            }
            if (!mk.curves.empty()) pv.marks.push_back(mk);
        }
        return pv;
    }

private:
    struct Made {
        bool ok = false;
        std::string message;
    };
    const char* m_name;
    bool m_hipOnly;
    Options m_opt;
    ObjectId m_object = 0;
    std::vector<std::vector<ON_3dPoint>> m_loops;
    std::vector<int> m_gables;  // Gables=Picked: the edges standing as gables
    mutable std::string m_cacheKey;
    mutable Made m_made;
    mutable SketchModel m_model;
    mutable s1001::RoofMade m_info;

    int type() const { return m_hipOnly ? 0 : m_opt.index("Type"); }
    bool picked() const { return !m_hipOnly && m_opt.yes("Gables"); }
    Prompt prompt() const
    {
        Prompt p;
        if (m_opt.asking()) {
            p.text = m_opt.askText();
            return p;
        }
        if (m_loops.empty()) {
            p.text = "Pick a level face, a closed loop of Sketch lines or a closed curve (options: Name=Value)";
            // a face or a loop of lines: what is under the click (a curve, else a face), as SketchFollowMe's path
            p.faceUnderCursor = p.curveUnderCursor = true;
        } else {
            p.text = s1001::roofTypeHasGables(RoofType(type()))
                         ? "Click an outline edge to make it a gable or not, Enter to make the roof, Name=Value to change it"
                         : "Enter to make the roof, Name=Value to change it, or pick another outline";
            p.pickEdges = p.pickCurve = true;
            p.pickFaces = !s1001::roofTypeHasGables(RoofType(type()));
        }
        p.options = m_opt.states();
        return p;
    }
    bool edgeEnds(int e, ON_3dPoint& a, ON_3dPoint& b) const
    {
        for (const auto& l : m_loops) {
            if (e < int(l.size())) {
                a = l[size_t(e)], b = l[(size_t(e) + 1) % l.size()];
                return true;
            }
            e -= int(l.size());
        }
        return false;
    }
    int edgeCount() const
    {
        int n = 0;
        for (const auto& l : m_loops) n += int(l.size());
        return n;
    }
    // The outline edge nearest a point in plan, within a tenth of the outline's size (-1: none).
    int nearestEdge(const ON_3dPoint& p) const
    {
        ON_BoundingBox box;
        for (const auto& l : m_loops)
            for (const auto& q : l) box.Set(q, true);
        const double within = std::max(0.1 * box.Diagonal().Length(), 1e-9);
        int best = -1;
        double bd = within;
        for (int e = 0; e < edgeCount(); ++e) {
            ON_3dPoint a, b;
            edgeEnds(e, a, b);
            const ON_Line ln(ON_3dPoint(a.x, a.y, 0), ON_3dPoint(b.x, b.y, 0));
            double t = 0;
            const ON_3dPoint q(p.x, p.y, 0);
            ln.ClosestPointTo(q, &t);
            const double d = ln.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(q);
            if (d < bd) bd = d, best = e;
        }
        return best;
    }
    std::vector<int> shownGables() const
    {
        if (picked()) return m_gables;
        if (m_made.ok) return m_info.gableEdges;
        return s1001::roofAutoGables(m_loops);
    }
    void toggle(int e)
    {
        if (!picked()) {
            m_gables = shownGables();
            std::string err;
            m_opt.apply("Gables=Picked", err);
        }
        auto it = std::find(m_gables.begin(), m_gables.end(), e);
        if (it != m_gables.end()) m_gables.erase(it);
        else m_gables.push_back(e);
        std::sort(m_gables.begin(), m_gables.end());
    }
    bool outlineFrom(CommandContext& ctx, const Input& in, std::string& err)
    {
        const Object* o = ctx.doc.find(in.object);
        if (!o) return err = "Pick a level face, a closed loop of Sketch lines or a closed curve.", false;
        std::vector<std::vector<ON_3dPoint>> loops;
        const double tol = ctx.doc.absoluteTolerance();
        if (isSketchObject(*o)) {
            auto m = sketchModelOf(ctx.doc, o->id);
            if (!m) return err = "That is not a Sketch object.", false;
            int f = in.kind == Input::Kind::Face ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) {
                const int e = edgeOf(ctx.doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point);
                if (e < 0) return err = "Pick a level face or a closed loop of Sketch lines.", false;
                for (int g : m->facesOfEdge(e))
                    if (std::abs(m->faces()[size_t(g)].normal.z) >= 0.999) f = g;
                if (f < 0) {
                    std::vector<ON_3dPoint> pts;
                    bool closed = false;
                    if (!chainOf(*m, e, false, pts, closed) || !closed) return err = "Those lines do not close a loop.", false;
                    loops = s1001::straightRunsJoined({pts}, m->tolerance());
                }
            }
            if (f >= 0 && !s1001::roofLoops(*m, f, loops, &err)) return false;
        } else {
            std::vector<ON_3dPoint> pts;
            bool closed = false;
            Input c = in;
            c.kind = Input::Kind::Curve;
            if (!pathFrom(ctx.doc, c, pts, closed) || !closed) return err = "Pick a closed curve.", false;
            loops = s1001::straightRunsJoined({pts}, tol);
        }
        if (loops.empty()) return err = "That outline has no area.", false;
        for (const auto& l : loops)
            for (const auto& q : l)
                if (std::abs(q.z - loops[0][0].z) > 10 * tol) return err = "The outline must be level.", false;
        m_object = o->id;
        m_loops = loops;
        m_gables.clear();
        if (picked()) m_gables = s1001::roofAutoGables(m_loops);
        m_cacheKey.clear();
        return true;
    }
    s1001::RoofSpec spec() const
    {
        s1001::RoofSpec p;
        p.type = RoofType(type());
        p.pitch = m_opt.get("Pitch");
        p.overhang = m_opt.get("Overhang");
        if (!m_hipOnly) {
            p.lowerPitch = m_opt.get("LowerPitch");
            p.fascia = m_opt.get("Fascia");
            p.ridgeLimit = m_opt.get("RidgeLimit");
        }
        if (picked()) {
            p.gables = m_gables;
            p.autoGables = false;
        }
        return p;
    }
    const Made& result(const CommandContext& ctx) const
    {
        std::string key = m_opt.signature();
        for (int g : m_gables) key += "g" + std::to_string(g);
        for (const auto& l : m_loops)
            for (const auto& q : l) key += num(q.x) + "," + num(q.y) + "," + num(q.z) + ";";
        if (key == m_cacheKey) return m_made;
        m_cacheKey = key;
        m_made = {};
        m_model = SketchModel(ctx.doc.absoluteTolerance());
        std::string why;
        if (!s1001::buildRoof(m_model, m_loops, spec(), &m_info, &why)) {
            m_made.message = why;
            m_model = SketchModel(ctx.doc.absoluteTolerance());
            return m_made;
        }
        m_made.ok = true;
        const RoofType t = RoofType(type());
        std::string msg = std::string(typeText(t)) + ": " + std::to_string(m_info.slopes) + " sloped face" + (m_info.slopes == 1 ? "" : "s");
        if (m_info.gables) msg += ", " + std::to_string(m_info.gables) + " gable" + (m_info.gables == 1 ? "" : "s");
        if (m_info.flats) msg += ", " + std::to_string(m_info.flats) + " flat";
        const double z = m_loops[0][0].z;
        msg += "; top " + lengthText(ctx.doc, m_info.topZ - z) + " above the outline";
        if (m_info.eaveZ < z - ctx.doc.absoluteTolerance()) msg += ", eaves " + lengthText(ctx.doc, z - m_info.eaveZ) + " below it";
        msg += ".";
        for (const auto& w : m_info.warnings) msg += " (" + w + ")";
        m_made.message = msg;
        return m_made;
    }
    Step commit(CommandContext& ctx)
    {
        const Made r = result(ctx);
        if (!r.ok) return cont(prompt(), r.message);
        const SketchModel model = m_model;
        const auto ids = storeSketch(ctx.doc, 0, model);
        const s1001::RoofSpec p = spec();
        for (ObjectId id : ids) {
            setSketchGroup(ctx.doc, id, true);
            // What the frame needs to know (SketchRafters, SketchRoofFrame): the eaves' overhang past the wall line.
            const Object* o = ctx.doc.find(id);
            auto us = o ? o->userStrings : std::vector<std::pair<std::string, std::string>>{};
            us.push_back({"SketchRoof.Type", typeWords()[size_t(type())]});
            us.push_back({"SketchRoof.Pitch", num(p.pitch)});
            us.push_back({"SketchRoof.Overhang", num(p.overhang)});
            ctx.doc.setObjectUserStrings(id, us);
        }
        m_opt.remember(ctx.doc);
        ctx.doc.setSketchParts({});
        return done(r.message);
    }
};

}  // namespace
}  // namespace dn

DN_COMMAND("SketchRoof", dn::SketchRoofCommand("SketchRoof", false))
DN_COMMAND("SketchHipRoof", dn::SketchRoofCommand("SketchHipRoof", true))

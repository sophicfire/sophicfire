// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD made from curves: SubDSweep1, SubDSweep2, SubDLoft (docs/commands/subd_sweep_loft.md); MultiPipe, MakeSubDFriendly,
// SubDUnfriend, SelSubDFriendlyCrv (docs/commands/subd_multipipe_friendly.md).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

#include "core/Command.h"
#include "core/Loft.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/SubDMultiPipe.h"
#include "core/SubDSweep.h"
#include "core/commands/LeftSelection.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
// Whether `typed` starts `word` (any case).
bool starts(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
std::string yesNo(bool b) { return b ? "Yes" : "No"; }
std::string endName(SubDEnd e) { return e == SubDEnd::None ? "None" : e == SubDEnd::Flat ? "Flat" : "Round"; }
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Curve* curveOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// "Name=Value" split; the value empty when only a name was typed.
std::pair<std::string, std::string> split(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}

std::optional<int> wholeNumber(const std::string& v, int lo, int hi)
{
    const auto n = parseNumber(v);
    if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < lo || *n > hi) return std::nullopt;
    return int(std::lround(*n));
}

void showSubD(Preview& pv, const ON_SubD& s)
{
    for (auto& line : subdWire(s)) pv.shapes.push_back(std::move(line));
}

// ---- SubDSweep1, SubDSweep2, SubDLoft

class SubDFromCurvesCommand : public Command {
public:
    enum class Kind { Sweep1, Sweep2, Loft };
    explicit SubDFromCurvesCommand(Kind k) : m_kind(k), m_o(remembered(k)) {}
    const char* name() const override
    {
        return m_kind == Kind::Sweep1 ? "SubDSweep1" : m_kind == Kind::Sweep2 ? "SubDSweep2" : "SubDLoft";
    }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_o.up = ctx.cplane.zaxis;
        const auto sel = ctx.doc.selected();
        if (m_kind == Kind::Loft) {
            int curves = 0;
            for (ObjectId id : sel) curves += curveOf(ctx.doc, id) ? 1 : 0;
            if (curves >= 2) return takeSections(ctx, true);
            m_stage = Stage::Sections;
            return cont(prompt());
        }
        // One curve chosen beforehand is the (first) path. Card 59E-1 (as Sweep1, LeftSelection.h): not one the last
        // command made and left selected (a section just drawn): the path is asked for, the curve stays selected and is
        // the cross-section at the next prompt's Enter.
        if (sel.size() == 1 && curveOf(ctx.doc, sel[0]) && leftSelectedByLastCommand(ctx.doc, sel[0])) {
            m_stage = Stage::Path1;
            return cont(prompt(), "Curve " + std::to_string(sel[0]) + " is still selected from the last command: it is not taken for the path. Pick the path; curve " +
                                      std::to_string(sel[0]) + " stays selected as a cross-section.");
        }
        if (sel.size() == 1 && curveOf(ctx.doc, sel[0])) {
            m_paths.push_back(sel[0]);
            ctx.doc.clearSelection();
            m_stage = m_kind == Kind::Sweep2 ? Stage::Path2 : Stage::Sections;
            return cont(prompt());
        }
        ctx.doc.clearSelection();
        m_stage = Stage::Path1;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Path1:
        case Stage::Path2:
            if (in.kind == Input::Kind::Curve && in.object && curveOf(ctx.doc, in.object)) {
                if (std::find(m_paths.begin(), m_paths.end(), in.object) != m_paths.end())
                    return cont(prompt(), "That curve is already a path.");
                m_paths.push_back(in.object);
                m_stage = m_kind == Kind::Sweep2 && m_stage == Stage::Path1 ? Stage::Path2 : Stage::Sections;
                return cont(prompt());
            }
            return cont(prompt(), "Pick a curve for the path.");
        case Stage::Sections:
            if (in.kind == Input::Kind::Enter) return takeSections(ctx, false);
            return cont(prompt(), "Select cross-section curves, then press Enter.");
        case Stage::Value:
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Options;
                return remake(ctx);
            }
            if (in.kind == Input::Kind::Text) {
                std::string why;
                if (!set(m_pending, in.text, ctx, why)) return cont(prompt(), why);
                m_stage = Stage::Options;
                return remake(ctx);
            }
            return cont(prompt());
        case Stage::Options:
            if (in.kind == Input::Kind::Enter) return make(ctx);
            if (in.kind == Input::Kind::Curve && in.object) {
                // A section clicked in the preview runs the other way.
                if (std::find(m_sections.begin(), m_sections.end(), in.object) == m_sections.end())
                    return remake(ctx, "Click a cross-section to turn it round, or press Enter.");
                if (!m_flipped.erase(in.object)) m_flipped.insert(in.object);
                return remake(ctx);
            }
            if (in.kind == Input::Kind::Text) {
                auto [key, value] = split(in.text);
                for (const OptionState& op : prompt().options)
                    if (starts(op.name, key)) {
                        std::string why;
                        if (value.empty() && !toggle(op.name, ctx)) {
                            m_pending = op.name;
                            m_stage = Stage::Value;
                            return cont(prompt());
                        }
                        if (!value.empty() && !set(op.name, value, ctx, why)) return remake(ctx, why);
                        return remake(ctx);
                    }
                return remake(ctx, "Unknown option.");
            }
            return remake(ctx);
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Path2 || m_stage == Stage::Sections) {
            for (ObjectId id : m_paths)
                if (const ON_Curve* c = curveOf(ctx.doc, id)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
            pv.highlight = true;
            return pv;
        }
        if (m_result) showSubD(pv, *m_result);
        // Where each section starts, so a twisted one shows.
        for (ObjectId id : m_sections)
            if (const ON_Curve* c = curveOf(ctx.doc, id)) pv.dots.push_back(c->PointAtStart());
        return pv;
    }

    static SubDSweepOptions& remembered(Kind k)
    {
        static std::map<Kind, SubDSweepOptions> o;
        return o[k];
    }

private:
    enum class Stage { Path1, Path2, Sections, Options, Value };

    bool pathsClosed(const CommandContext& ctx) const
    {
        for (ObjectId id : m_paths)
            if (const ON_Curve* c = curveOf(ctx.doc, id); !c || !c->IsClosed()) return false;
        return !m_paths.empty();
    }
    bool sectionsClosed(const CommandContext& ctx) const
    {
        for (ObjectId id : m_sections)
            if (const ON_Curve* c = curveOf(ctx.doc, id); !c || !c->IsClosed()) return false;
        return !m_sections.empty();
    }

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Path1:
            p.text = m_kind == Kind::Sweep2 ? "Select the first path" : "Select the path";
            p.pickCurve = true;
            return p;
        case Stage::Path2:
            p.text = "Select the second path";
            p.pickCurve = true;
            return p;
        case Stage::Sections:
            p.text = m_kind == Kind::Loft ? "Select cross-section curves in order. Press Enter when done"
                                          : "Select cross-section curves. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            return p;
        case Stage::Value:
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            if (m_pending == "Frame") p.options = {{"Freeform", ""}, {"RoadLike", ""}};
            if (m_pending == "Cap") p.options = {{"None", ""}, {"Flat", ""}};
            return p;
        case Stage::Options:
            p.text = "Press Enter to make the SubD. Click a cross-section to turn it round";
            p.pickCurve = true;
            for (const std::string& n : optionNames()) p.options.push_back({n, valueOf(n)});
            return p;
        }
        return p;
    }

    std::vector<std::string> optionNames() const
    {
        std::vector<std::string> n;
        if (m_kind != Kind::Loft) n.push_back("PathSegments");
        n.push_back("PointCount");
        if (m_kind == Kind::Sweep1) n.push_back("Frame");
        if (m_kind == Kind::Loft ? m_sections.size() >= 3 : m_closable) n.push_back("Closed");
        if (m_capable) n.push_back("Cap");
        n.push_back("Interpolate");
        return n;
    }
    std::string valueOf(const std::string& o) const
    {
        if (o == "PathSegments") return std::to_string(m_o.pathSegments);
        if (o == "PointCount") return std::to_string(m_o.pointCount);
        if (o == "Frame") return m_o.frame == SweepFrame::Freeform ? "Freeform" : "RoadLike";
        if (o == "Closed") return yesNo(m_o.closed);
        if (o == "Cap") return endName(m_o.cap);
        if (o == "Interpolate") return yesNo(m_o.interpolate);
        return {};
    }
    // Yes/No and two-way options switch over when only their name is typed; false for the ones that ask a value.
    bool toggle(const std::string& o, CommandContext&)
    {
        if (o == "Frame") m_o.frame = m_o.frame == SweepFrame::Freeform ? SweepFrame::Roadlike : SweepFrame::Freeform;
        else if (o == "Closed") m_o.closed = !m_o.closed;
        else if (o == "Cap") m_o.cap = m_o.cap == SubDEnd::None ? SubDEnd::Flat : SubDEnd::None;
        else if (o == "Interpolate") m_o.interpolate = !m_o.interpolate;
        else return false;
        return true;
    }
    bool set(const std::string& o, const std::string& v, CommandContext&, std::string& why)
    {
        if (o == "PathSegments" || o == "PointCount") {
            const auto n = wholeNumber(v, o == "PointCount" ? 3 : 1, 256);
            if (!n) {
                why = std::string("Type a whole number from ") + (o == "PointCount" ? "3" : "1") + " to 256.";
                return false;
            }
            (o == "PathSegments" ? m_o.pathSegments : m_o.pointCount) = *n;
            return true;
        }
        if (o == "Frame") {
            if (starts("Freeform", v)) m_o.frame = SweepFrame::Freeform;
            else if (starts("RoadLike", v)) m_o.frame = SweepFrame::Roadlike;
            else return why = "Choose Freeform or RoadLike.", false;
            return true;
        }
        if (o == "Cap") {
            if (starts("None", v)) m_o.cap = SubDEnd::None;
            else if (starts("Flat", v)) m_o.cap = SubDEnd::Flat;
            else return why = "Choose None or Flat.", false;
            return true;
        }
        if (o == "Closed" || o == "Interpolate") {
            bool& b = o == "Closed" ? m_o.closed : m_o.interpolate;
            if (starts("Yes", v)) b = true;
            else if (starts("No", v)) b = false;
            else return why = "Choose Yes or No.", false;
            return true;
        }
        why = "Unknown option.";
        return false;
    }

    Step takeSections(CommandContext& ctx, bool chosenBefore)
    {
        m_sections.clear();
        std::vector<ObjectId> ids;
        std::map<long, int> perBatch;
        for (const auto& [id, batch] : ctx.doc.selectionOrder())
            if (curveOf(ctx.doc, id) && std::find(m_paths.begin(), m_paths.end(), id) == m_paths.end()) {
                ids.push_back(id);
                ++perBatch[batch];
            }
        if (ids.empty() || (m_kind == Kind::Loft && ids.size() < 2)) {
            m_stage = Stage::Sections;
            return cont(prompt(), m_kind == Kind::Loft ? "Select at least two curves." : "Select at least one cross-section curve.");
        }
        if (m_kind == Kind::Loft) {
            // Picked one by one: in that order; chosen together (a box): from one end of the row.
            bool oneByOne = !chosenBefore;
            for (const auto& [batch, n] : perBatch) oneByOne = oneByOne && n == 1 && batch >= 0;
            if (!oneByOne) {
                std::vector<const ON_Curve*> cs;
                for (ObjectId id : ids) cs.push_back(curveOf(ctx.doc, id));
                std::vector<ObjectId> sorted;
                for (size_t i : spatialOrder(cs)) sorted.push_back(ids[i]);
                ids = sorted;
            }
        }
        m_sections = ids;
        ctx.doc.clearSelection();
        m_closable = m_kind == Kind::Loft ? false : pathsClosed(ctx);
        m_capable = sectionsClosed(ctx);
        // A closed path goes round by default (as Sweep1).
        if (m_kind != Kind::Loft) m_o.closed = m_closable;
        m_stage = Stage::Options;
        return remake(ctx);
    }

    Step remake(CommandContext& ctx, std::string msg = {})
    {
        std::vector<const ON_Curve*> sections;
        std::vector<std::unique_ptr<ON_Curve>> turned;
        for (ObjectId id : m_sections) {
            const ON_Curve* c = curveOf(ctx.doc, id);
            if (!c) continue;
            if (m_flipped.count(id)) {
                turned.emplace_back(c->DuplicateCurve());
                turned.back()->Reverse();
                // A closed section keeps its start where it was.
                if (turned.back()->IsClosed()) turned.back()->ChangeClosedCurveSeam(turned.back()->Domain().Max());
                c = turned.back().get();
            }
            sections.push_back(c);
        }
        SubDSweepOptions o = m_o;
        if (m_kind == Kind::Loft) o.closed = m_o.closed && sections.size() >= 3;
        else o.closed = m_o.closed && m_closable;
        if (!m_capable) o.cap = SubDEnd::None;
        SubDMade r;
        if (m_kind == Kind::Sweep1) r = subdSweep1(*curveOf(ctx.doc, m_paths[0]), sections, o);
        else if (m_kind == Kind::Sweep2) r = subdSweep2(*curveOf(ctx.doc, m_paths[0]), *curveOf(ctx.doc, m_paths[1]), sections, o);
        else r = subdLoft(sections, o);
        m_result = std::shared_ptr<const ON_SubD>(r.subd.release());
        m_note = r.note;
        if (!m_result && msg.empty()) msg = r.error;
        if (m_result && msg.empty() && !r.note.empty() && r.note != m_said) msg = m_said = r.note;
        return cont(prompt(), msg);
    }

    Step make(CommandContext& ctx)
    {
        if (!m_result) return remake(ctx, "The SubD could not be made with these curves and options.");
        const Object* first = ctx.doc.find(m_paths.empty() ? m_sections[0] : m_paths[0]);
        const ObjectId id = ctx.doc.add(*m_result, first ? first->layer : -1);
        ctx.doc.setSelection({id});
        remembered(m_kind) = m_o;
        const auto net = subdNet(*m_result);
        return {Step::State::Done, {},
                "1 SubD made (" + count(long(net.pts.size()), "control point", "control points") + ", " +
                    count(long(net.faces.size()), "face", "faces") + ")."};
    }

    Kind m_kind;
    SubDSweepOptions m_o;
    Stage m_stage = Stage::Path1;
    std::vector<ObjectId> m_paths, m_sections;
    std::set<ObjectId> m_flipped;
    bool m_closable = false, m_capable = false;
    std::string m_pending, m_note, m_said;
    std::shared_ptr<const ON_SubD> m_result;
};

// ---- MultiPipe

class MultiPipeCommand : public Command {
public:
    const char* name() const override { return "MultiPipe"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_o = remembered();
        m_o.nodeRadii.clear();
        m_o.tol = ctx.doc.absoluteTolerance();
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx.doc, id)) m_curves.push_back(id);
        if (!m_curves.empty()) {
            ctx.doc.clearSelection();
            if (ctx.optionsWaiting) {  // card 39Z: made once the options typed with the name are all given
                m_stale = true;
                m_stage = Stage::Options;
                return cont(prompt());
            }
            return remake(ctx);
        }
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves, then press Enter.");
            for (ObjectId id : ctx.doc.selected())
                if (curveOf(ctx.doc, id)) m_curves.push_back(id);
            if (m_curves.empty()) return cont(prompt(), "Select at least one curve.");
            ctx.doc.clearSelection();
            return remake(ctx);
        case Stage::Value:
        case Stage::NodeRadius: {
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Options;
                return remake(ctx);
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
            std::string why;
            if (m_stage == Stage::NodeRadius) {
                const auto r = parseNumber(in.text);
                if (!r || *r <= 0) return cont(prompt(), "Type a radius more than 0.");
                std::erase_if(m_o.nodeRadii, [&](const auto& nr) { return nr.first.DistanceTo(m_node) < 1e-9; });
                m_o.nodeRadii.push_back({m_node, *r});
                // Card 39Z: a node's radius does not remake the pipe at once (22 nodes typed in a row took 82 s, each
                // remaking the whole pipe): the preview shows the radius as a ring round the node, and the pipe is made
                // again with every radius when an option changes or Enter makes it.
                m_stale = true;
                m_stage = Stage::Options;
                return cont(prompt());
            } else if (!set(m_pending, in.text, why)) {
                return cont(prompt(), why);
            }
            m_stage = Stage::Options;
            return remake(ctx);
        }
        case Stage::Options: {
            if (in.kind == Input::Kind::Enter) return make(ctx);
            std::optional<ON_3dPoint> at;
            if (in.kind == Input::Kind::Point) at = in.point;
            if (in.kind == Input::Kind::Text) {
                auto [key, value] = split(in.text);
                for (const OptionState& op : prompt().options)
                    if (starts(op.name, key)) {
                        std::string why;
                        if (value.empty()) {
                            if (op.name == "FitToCurves") {
                                m_o.fit = !m_o.fit;
                                return remake(ctx);
                            }
                            m_pending = op.name;
                            m_stage = Stage::Value;
                            return cont(prompt());
                        }
                        if (!set(op.name, value, why)) return m_stale ? cont(prompt(), why) : remake(ctx, why);
                        if (ctx.optionsWaiting) {  // card 39Z: more options follow: the pipe is made after the last
                            m_stale = true;
                            return cont(prompt());
                        }
                        return remake(ctx);
                    }
                at = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
                if (!at) return remake(ctx, "Unknown option.");
            }
            if (at) {
                if (m_stale && m_nodes.empty()) remake(ctx);  // card 39Z: the nodes are known once the pipe is made
                // The node nearest the point (within a few radii) gets its own radius.
                int best = -1;
                double near = std::max(3 * m_o.radius, 1e-6);
                for (size_t k = 0; k < m_nodes.size(); ++k)
                    if (const double d = m_nodes[k].DistanceTo(*at); d < near) near = d, best = int(k);
                if (best < 0) return remake(ctx, "Click nearer a node (where the curves meet or end).");
                m_node = m_nodes[size_t(best)];
                m_stage = Stage::NodeRadius;
                return cont(prompt());
            }
            return remake(ctx);
        }
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        // Card 39Z: the pipe's lines worked out once per pipe made, not at every input (0.2 s each for the chair's frame:
        // the window asks for the preview after every word given).
        if (m_result && m_wireOf != m_result) {
            Preview lines;
            showSubD(lines, *m_result);
            m_wire = std::move(lines.shapes);
            m_wireOf = m_result;
        }
        if (m_result) pv.shapes = m_wire;
        pv.dots = m_nodes;
        if (m_stage == Stage::NodeRadius) pv.markers.push_back(m_node);
        for (const auto& [p, r] : m_o.nodeRadii) {
            char b[32];
            std::snprintf(b, sizeof b, "R %.3g", r);
            pv.labels.push_back({p, b});
            // Card 39Z: the radius as rings round the node (three planes), drawn at once; the pipe follows on Enter.
            if (m_stale)
                for (int axis = 0; axis < 3; ++axis) {
                    PreviewPolyline ring;
                    for (int k = 0; k <= 32; ++k) {
                        const double a = 2 * ON_PI * k / 32, c = r * std::cos(a), s = r * std::sin(a);
                        ring.push_back(axis == 0 ? p + ON_3dVector(c, s, 0) : axis == 1 ? p + ON_3dVector(c, 0, s) : p + ON_3dVector(0, c, s));
                    }
                    pv.guides.push_back(std::move(ring));
                }
        }
        return pv;
    }

    static MultiPipeOptions& remembered()
    {
        static MultiPipeOptions o;
        return o;
    }

private:
    enum class Stage { Select, Options, Value, NodeRadius };

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select curves for the pipe. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            return p;
        case Stage::Value:
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            if (m_pending == "Cap") p.options = {{"None", ""}, {"Flat", ""}, {"Round", ""}};
            if (m_pending == "Sides") p.options = {{"4", ""}, {"6", ""}, {"8", ""}};
            if (m_pending == "StrutSegments") p.options = {{"0", ""}, {"1", ""}, {"2", ""}, {"3", ""}};
            return p;
        case Stage::NodeRadius: {
            double r = m_o.radius;
            for (const auto& [at, nr] : m_o.nodeRadii)
                if (at.DistanceTo(m_node) < 1e-9) r = nr;
            char b[48];
            std::snprintf(b, sizeof b, "%.4g", r);
            p.text = std::string("Radius at this node <") + b + ">";
            return p;
        }
        case Stage::Options:
            p.text = m_stale ? "Click a node to give it its own radius. Press Enter to make the pipe with the radii given"
                             : "Click a node to give it its own radius. Press Enter to make the pipe";
            // Sides: points round each ring; StrutSegments: rings along each piece between its ends (the user, 2026-11-15:
            // "Segments" read as the pieces' segments, which should go down to 0).
            p.options = {{"Radius", valueOf("Radius")}, {"Sides", valueOf("Sides")}, {"StrutSegments", valueOf("StrutSegments")},
                         {"Cap", valueOf("Cap")}, {"FitToCurves", valueOf("FitToCurves")}};
            return p;
        }
        return p;
    }
    std::string valueOf(const std::string& o) const
    {
        if (o == "Radius") {
            char b[48];
            std::snprintf(b, sizeof b, "%.4g", m_o.radius);
            return b;
        }
        if (o == "Sides") return std::to_string(m_o.sides);
        if (o == "StrutSegments") return std::to_string(m_o.strutSegments);
        if (o == "Cap") return endName(m_o.cap);
        if (o == "FitToCurves") return yesNo(m_o.fit);
        return {};
    }
    bool set(const std::string& o, const std::string& v, std::string& why)
    {
        if (o == "Radius") {
            const auto r = parseNumber(v);
            if (!r || *r <= 0) return why = "Type a radius more than 0.", false;
            m_o.radius = *r;
            return true;
        }
        if (o == "Sides") {
            const auto n = wholeNumber(v, 3, 16);
            if (!n) return why = "Type a whole number from 3 to 16 (4, 6 or 8 work best).", false;
            m_o.sides = *n;
            return true;
        }
        if (o == "StrutSegments") {
            const auto n = wholeNumber(v, 0, 64);
            if (!n) return why = "Type a whole number from 0 to 64.", false;
            m_o.strutSegments = *n;
            return true;
        }
        if (o == "Cap") {
            if (starts("None", v)) m_o.cap = SubDEnd::None;
            else if (starts("Flat", v)) m_o.cap = SubDEnd::Flat;
            else if (starts("Round", v)) m_o.cap = SubDEnd::Round;
            else return why = "Choose None, Flat or Round.", false;
            return true;
        }
        if (o == "FitToCurves") {
            if (starts("Yes", v)) m_o.fit = true;
            else if (starts("No", v)) m_o.fit = false;
            else return why = "Choose Yes or No.", false;
            return true;
        }
        why = "Unknown option.";
        return false;
    }

    Step remake(CommandContext& ctx, std::string msg = {})
    {
        m_stage = Stage::Options;
        std::vector<const ON_Curve*> cs;
        for (ObjectId id : m_curves)
            if (const ON_Curve* c = curveOf(ctx.doc, id)) cs.push_back(c);
        MultiPipeMade r = multiPipe(cs, m_o);
        m_result = std::shared_ptr<const ON_SubD>(r.subd.release());
        m_nodes = r.nodes;
        m_stale = false;
        if (!m_result && msg.empty()) msg = r.error;
        if (m_result && !r.thinned.empty()) {
            double least = r.thinned.front().second;
            for (const auto& t : r.thinned) least = std::min(least, t.second);
            char buf[64], at[96];
            std::snprintf(buf, sizeof buf, "%.3g", least);
            const ON_3dPoint& q = r.thinned.front().first;
            std::snprintf(at, sizeof at, "%.4g,%.4g,%.4g", q.x, q.y, q.z);
            const std::string note = count(long(r.thinned.size()), "joint", "joints") +
                                     " made thinner to fit (the pieces there are too short or meet at too small an angle for the "
                                     "radius; down to " + std::string(buf) + "): first at " + at + ".";
            msg = msg.empty() ? note : msg + " " + note;
        }
        // Joints that could not be made, and pieces left out: the rest is made (the user, 2026-12-07).
        auto where = [](const ON_3dPoint& q) {
            char at[96];
            std::snprintf(at, sizeof at, "%.4g,%.4g,%.4g", q.x, q.y, q.z);
            return std::string(at);
        };
        if (m_result && !r.unjoined.empty()) {
            const std::string note = count(long(r.unjoined.size()), "joint", "joints") +
                                     " left unjoined (the curves there meet at too small an angle, or are too short, for the "
                                     "radius; their pipes end there): first at " + where(r.unjoined.front()) + ".";
            msg = msg.empty() ? note : msg + " " + note;
        }
        if (m_result && !r.skipped.empty()) {
            const std::string note = count(long(r.skipped.size()), "piece", "pieces") +
                                     " too short for the radius left out: first near " + where(r.skipped.front()) + ".";
            msg = msg.empty() ? note : msg + " " + note;
        }
        if (r.onAnother > 0) {
            const std::string note = count(long(r.onAnother), "curve lies", "curves lie") + " on top of another (the same line twice): left out.";
            msg = msg.empty() ? note : note + " " + msg;
        }
        return cont(prompt(), msg);
    }

    Step make(CommandContext& ctx)
    {
        std::string note;
        if (m_stale) {
            // Card 39Z: node radii were given since the pipe was last made: made once now, with all of them.
            const Step s = remake(ctx);
            if (!m_result) return s;
            note = s.message;
        }
        if (!m_result) return remake(ctx, "The pipe could not be made with these curves and options.");
        const Object* first = ctx.doc.find(m_curves[0]);
        const ObjectId id = ctx.doc.add(*m_result, first ? first->layer : -1);
        ctx.doc.setSelection({id});
        MultiPipeOptions keep = m_o;
        keep.nodeRadii.clear();
        remembered() = keep;
        const auto net = subdNet(*m_result);
        return {Step::State::Done, {},
                "1 SubD pipe made (" + count(long(net.pts.size()), "control point", "control points") + ", " +
                    count(long(m_nodes.size()), "node", "nodes") + ")." + (note.empty() ? "" : " " + note)};
    }

    MultiPipeOptions m_o;
    bool m_stale = false;  // node radii given since the pipe was last made (card 39Z)
    mutable std::shared_ptr<const ON_SubD> m_wireOf;  // the pipe m_wire was drawn from (card 39Z)
    mutable std::vector<PreviewPolyline> m_wire;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_curves;
    std::vector<ON_3dPoint> m_nodes;
    ON_3dPoint m_node = ON_3dPoint::UnsetPoint;
    std::string m_pending;
    std::shared_ptr<const ON_SubD> m_result;
};

// ---- MakeSubDFriendly, SubDUnfriend, SelSubDFriendlyCrv

class SubDFriendlyCommand : public Command {
public:
    enum class Kind { Make, Unfriend, Select };
    explicit SubDFriendlyCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        return m_kind == Kind::Make ? "MakeSubDFriendly" : m_kind == Kind::Unfriend ? "SubDUnfriend" : "SelSubDFriendlyCrv";
    }

    Step start(CommandContext& ctx, const std::string&) override
    {
        Document& doc = ctx.doc;
        if (m_kind == Kind::Select) {
            std::vector<ObjectId> ids;
            for (const Object& o : doc.objects())
                if (const auto* c = ON_Curve::Cast(o.geometry.get()); c && isSubDFriendly(*c) && doc.isSelectable(o) && !doc.isSelected(o.id))
                    ids.push_back(o.id);
            if (ids.empty()) return {Step::State::Done, {}, "No SubD-friendly curves to add to the selection."};
            doc.selectBatch(ids);
            return {Step::State::Done, {}, count(long(ids.size()), "SubD-friendly curve", "SubD-friendly curves") + " added to the selection."};
        }
        if (!targets(ctx).empty()) return run(ctx);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            auto [key, value] = split(in.text);
            if (m_kind == Kind::Make && starts("PointCount", key)) {
                if (value.empty()) return cont(prompt(), "Type PointCount=<number>, or Auto.");
                if (starts("Auto", value)) m_points = 0;
                else if (const auto n = wholeNumber(value, 4, 256)) m_points = *n;
                else return cont(prompt(), "Type a whole number from 4 to 256, or Auto.");
                return cont(prompt());
            }
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (targets(ctx).empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        return run(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_kind == Kind::Make ? "Select curves to make SubD-friendly. Press Enter when done"
                                      : "Select SubD-friendly curves to make ordinary. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        if (m_kind == Kind::Make) p.options = {{"PointCount", m_points ? std::to_string(m_points) : "Auto"}};
        return p;
    }
    std::vector<ObjectId> targets(const CommandContext& ctx) const
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx.doc, id)) ids.push_back(id);
        return ids;
    }
    Step run(CommandContext& ctx)
    {
        int changed = 0, skipped = 0;
        std::string why;
        for (ObjectId id : targets(ctx)) {
            const ON_Curve* c = curveOf(ctx.doc, id);
            if (m_kind == Kind::Make) {
                auto f = subdFriendlyCurve(*c, m_points ? m_points : suggestedFriendlyPoints(*c), &why);
                if (!f) {
                    ++skipped;
                    continue;
                }
                ctx.doc.replace(id, *f);
                ++changed;
            } else {
                ON_wString v;
                if (!c->GetUserString(kSubDFriendlyKey, v)) {
                    ++skipped;
                    continue;
                }
                std::unique_ptr<ON_Curve> plain(c->DuplicateCurve());
                plain->SetUserString(kSubDFriendlyKey, nullptr);
                ctx.doc.replace(id, *plain);
                ++changed;
            }
        }
        std::string msg = m_kind == Kind::Make ? count(changed, "curve", "curves") + " made SubD-friendly."
                                               : count(changed, "curve", "curves") + " made ordinary.";
        if (skipped)
            msg += " " + count(skipped, "curve", "curves") + (m_kind == Kind::Make ? " could not be changed." : " were not SubD-friendly.") +
                   (why.empty() ? "" : " " + why);
        if (!changed) return {Step::State::Cancelled, {}, msg};
        return {Step::State::Done, {}, msg};
    }

    Kind m_kind;
    int m_points = 0;  // 0: suggested per curve
};

}  // namespace

}  // namespace dn

DN_COMMAND("SubDSweep1", dn::SubDFromCurvesCommand(dn::SubDFromCurvesCommand::Kind::Sweep1))
DN_COMMAND("SubDSweep2", dn::SubDFromCurvesCommand(dn::SubDFromCurvesCommand::Kind::Sweep2))
DN_COMMAND("SubDLoft", dn::SubDFromCurvesCommand(dn::SubDFromCurvesCommand::Kind::Loft))
DN_COMMAND("MultiPipe", dn::MultiPipeCommand())
DN_COMMAND("MakeSubDFriendly", dn::SubDFriendlyCommand(dn::SubDFriendlyCommand::Kind::Make))
DN_COMMAND("SubDUnfriend", dn::SubDFriendlyCommand(dn::SubDFriendlyCommand::Kind::Unfriend))
DN_COMMAND("SelSubDFriendlyCrv", dn::SubDFriendlyCommand(dn::SubDFriendlyCommand::Kind::Select))

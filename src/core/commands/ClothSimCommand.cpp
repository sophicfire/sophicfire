// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63B (docs/commands/batch63_pattern_cloth.md, "63B 布料求解"): ClothSim, the pattern pieces sewn and draped in a
// viewport preview (core/Cloth.h). It plays at once: the window asks Command::poll every 30 ms and the cloth runs for about
// 12 ms each time (a few iterations at a time, so the window never waits long). Space pauses and plays; Reset starts again
// from the placements; a drag on the cloth pulls it (Solver::grab), a click without dragging pins the cloth there.
// MeshDensity, SeamStrength, Stiffness and Damping keep WEINKLE's names and ranges and are the document's (DNURBS.Cloth):
// this run works on its own copy and writes it back when the cloth is kept (Enter), in the same undo step as the cloth's
// meshes on the 布料 layer. A piece's shrink changed while it plays (the Properties panel) is eased in.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "core/Cloth.h"
#include "core/Command.h"
#include "core/Meshing.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool named(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.rfind(t, 0) == 0 && (t.size() >= 3 || t.size() == n.size());
}
std::string resolve(const std::string& typed, std::initializer_list<const char*> names)
{
    std::string best;
    for (const char* n : names) {
        if (lower(typed) == lower(n)) return n;
        if (named(typed, n) && (best.empty() || std::string(n).size() < best.size())) best = n;
    }
    return best;
}
std::pair<std::string, std::string> splitEq(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    auto trim = [](std::string s) {
        while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
        return s;
    };
    return {trim(text.substr(0, eq)), trim(text.substr(eq + 1))};
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "y" || l == "true" || l == "on" || l == "1";
}

// WEINKLE's sliders: name, range, whole numbers.
struct Range {
    const char* name;
    double lo, hi;
    bool whole;
};
constexpr Range kRanges[] = {{"MeshDensity", 10, 42, true}, {"SeamStrength", 0.2, 1, false}, {"Stiffness", 0.2, 1, false}, {"Damping", 0.9, 0.999, false}};

}  // namespace

class ClothSimCommand : public Command {
public:
    const char* name() const override { return "ClothSim"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (pieceObjects(ctx.doc).empty())
            return {Step::State::Cancelled, {}, "There are no pattern pieces: Pattern makes one from a closed planar curve, Seam sews two."};
        m_doc = &ctx.doc;
        m_o.params = clothParams(ctx.doc);
        // Objects selected first (not the pieces) are what the cloth collides with; none: every shown solid.
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (o && !o->pattern && !pieceOfProxy(ctx.doc, *o) && !isClothResult(*o)) m_o.obstacles.push_back(id);
        }
        m_o.collideAll = m_o.obstacles.empty();
        std::string said;
        if (!args.empty()) said = applyTyped(ctx, args);
        std::string why;
        if (!m_sim.setup(ctx.doc, m_o, &why)) return {Step::State::Cancelled, {}, why};
        m_playing = true;
        std::string msg = "Cloth: " + m_sim.status().line() + ".";
        for (const std::string& p : m_sim.meshing().problems) msg += " " + p + ".";
        if (!said.empty()) msg += " " + said;
        return cont(prompt(), msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        ++m_changes;
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) {
                m_asking.clear();
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, "The cloth was dropped (the model is as it was)."};
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) {
                m_asking.clear();
                return cont(prompt());
            }
            if (in.kind != Input::Kind::Text) return cont(prompt(), "Type a number.");
            const std::string why = setNumber(ctx, m_asking, in.text);
            if (why.empty()) m_asking.clear();
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Text) {
            const std::string said = applyTyped(ctx, in.text);  // first: the prompt shows what it changed
            return cont(prompt(), said);
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        return cont(prompt());
    }

    bool poll(std::string&) override
    {
        if (!m_sim.ready() || !m_doc) return false;
        // A shrink changed in the Properties panel while it plays: eased in.
        for (const ClothPieceMesh& pm : m_sim.meshing().pieces)
            if (const Object* o = pieceByUuid(*m_doc, pm.uuid); o && std::fabs(o->pattern->shrink - pm.shrink) > 1e-12) {
                m_sim.setShrink(pm.uuid, o->pattern->shrink);
                m_playing = true;
            }
        if (!m_playing && !m_sim.dragging()) return false;
        if (m_sim.solver().atRest() && !m_sim.dragging()) return false;
        m_sim.frame(0.012);
        return true;
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_sim.ready()) return pv;
        // The meshes and the status made again only when the cloth moved (the window asks on every mouse move too).
        const long long stamp = m_sim.solver().iterations() * 1000003LL + m_changes;
        if (stamp != m_stamp) {
            m_stamp = stamp;
            m_shown.clear();
            const auto meshes = m_sim.meshes();
            for (size_t i = 0; i < meshes.size(); ++i)
                m_shown.push_back({std::make_shared<DisplayMesh>(displayOfMeshObject(meshes[i])), m_sim.meshing().pieces[i].color});
            m_status = m_sim.status();
        }
        pv.meshes = m_shown;
        const ClothStatus& st = m_status;
        for (const auto& g : st.seamGaps)
            if (g.open) pv.labels.push_back({g.where, g.name + " open " + num(g.gap)});
        for (const auto& gr : m_sim.solver().grabs()) {
            pv.markers.push_back(gr.target);
            pv.guides.push_back({m_sim.solver().positions()[size_t(gr.particle)], gr.target});
        }
        for (const auto& p : m_pins) pv.markers.push_back(p.second);
        char b[96];
        std::snprintf(b, sizeof b, " (%.1f ms, %d iterations a frame)", st.frameMs, st.frameIterations);
        pv.readout = st.line() + (m_playing ? std::string(b) : std::string(" (paused)"));
        return pv;
    }

    const ClothSim& sim() const { return m_sim; }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + valueOf(m_asking) + ">";
            for (const Range& r : kRanges)
                if (m_asking == r.name) p.text = m_asking + " (" + num(r.lo) + " to " + num(r.hi) + ") <" + valueOf(m_asking) + ">";
            return p;
        }
        p.text = m_playing ? "Cloth plays: drag it to pull, click to pin, Space pauses. Press Enter to keep it"
                           : "Paused: Space plays, drag to pull, click to pin. Press Enter to keep it";
        p.brushDrag = true;
        p.noSnap = true;
        p.spaceTyped = "Pause";
        p.options = {{"Pause", m_playing ? "No" : "Yes"},
                     {"Reset", ""},
                     {"MeshDensity", valueOf("MeshDensity")},
                     {"SeamStrength", valueOf("SeamStrength")},
                     {"Stiffness", valueOf("Stiffness")},
                     {"Damping", valueOf("Damping")},
                     {"Floor", m_o.floor ? "Yes" : "No"},
                     {"FloorHeight", num(m_o.floorZ)},
                     {"Pressure", num(m_o.pressure)},
                     {"SelfCollide", m_o.selfCollide ? "Yes" : "No"}};  // card 68A
        return p;
    }

    std::string valueOf(const std::string& n) const
    {
        const ClothParams& p = m_o.params;
        if (n == "MeshDensity") return num(p.meshDensity);
        if (n == "SeamStrength") return num(p.seamStrength);
        if (n == "Stiffness") return num(p.stiffness);
        if (n == "Damping") return num(p.damping);
        if (n == "FloorHeight") return num(m_o.floorZ);
        if (n == "Pressure") return num(m_o.pressure);
        return {};
    }

    std::string setNumber(CommandContext& ctx, const std::string& n, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (!v || !std::isfinite(*v)) return n + " takes a number.";
        ClothParams p = m_o.params;
        for (const Range& r : kRanges) {
            if (n != r.name) continue;
            if (*v < r.lo - 1e-12 || *v > r.hi + 1e-12 || (r.whole && std::floor(*v) != *v))
                return std::string(r.name) + " is " + (r.whole ? "a whole number " : "") + "from " + num(r.lo) + " to " + num(r.hi) + " (WEINKLE's range).";
            if (n == "MeshDensity") p.meshDensity = *v;
            else if (n == "SeamStrength") p.seamStrength = *v;
            else if (n == "Stiffness") p.stiffness = *v;
            else p.damping = *v;
            m_o.params = p;
            if (m_sim.ready()) m_sim.setParams(p);
            m_playing = true;
            (void)ctx;
            return {};
        }
        if (n == "FloorHeight" || n == "Pressure") {
            if (n == "Pressure" && (*v < 0 || *v > 10)) return "Pressure is from 0 to 10.";
            (n == "FloorHeight" ? m_o.floorZ : m_o.pressure) = *v;
            restartKeepingPlace(ctx);
            return {};
        }
        return "Unknown option.";
    }

    // Floor and pressure change the goals: made again, the cloth where it is.
    void restartKeepingPlace(CommandContext&)
    {
        if (!m_sim.ready()) return;
        m_sim.setOptions(m_o);
        m_playing = true;
    }

    std::string applyTyped(CommandContext& ctx, const std::string& text)
    {
        std::vector<std::string> words;
        {
            std::string w;
            for (char c : text) {
                if (std::isspace((unsigned char)c)) {
                    if (!w.empty()) words.push_back(w), w.clear();
                } else w += c;
            }
            if (!w.empty()) words.push_back(w);
        }
        std::string said;
        for (const std::string& w : words) {
            const std::string s = applyOne(ctx, w);
            if (!s.empty()) said = s;
        }
        return said;
    }

    std::string applyOne(CommandContext& ctx, const std::string& text)
    {
        const auto [typed, value] = splitEq(text);
        const std::string n = resolve(typed, {"Pause", "Reset", "MeshDensity", "SeamStrength", "Stiffness", "Damping", "Floor", "FloorHeight", "Pressure",
                                                   "SelfCollide"});
        if (n.empty()) return "Unknown input: \"" + text + "\"";
        if (n == "Pause") {
            m_playing = value.empty() ? !m_playing : !yes(value);
            return m_playing ? std::string() : "Paused.";
        }
        if (n == "Reset") {
            if (m_sim.ready()) m_sim.reset();
            m_pins.clear();
            m_playing = true;
            return "Started again from the placements.";
        }
        if (n == "Floor") {
            m_o.floor = value.empty() ? !m_o.floor : yes(value);
            restartKeepingPlace(ctx);
            return {};
        }
        if (n == "SelfCollide") {  // card 68A: cloth against itself and other cloth
            m_o.selfCollide = value.empty() ? !m_o.selfCollide : yes(value);
            restartKeepingPlace(ctx);
            return {};
        }
        if (value.empty()) {
            m_asking = n;
            return {};
        }
        return setNumber(ctx, n, value);
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (!ctx.cursorRay) return cont(prompt());
        const ON_Line ray = *ctx.cursorRay;
        const double px = ctx.pixelSize && in.point.IsValid() ? ctx.pixelSize(in.point) : 0;
        const double radius = px > 0 ? 10 * px : 2 * m_sim.meshing().cell;
        if (in.part == 0) {
            m_downRay = ray;
            m_moved = false;
            m_pixel = px;
            m_sim.grab(ray, radius);
            return cont(prompt());
        }
        if (in.part == 1) {
            // Moved: more than a few pixels from where it went down (the ray's direction turned that much).
            const double tol = (m_pixel > 0 ? 3 * m_pixel : 0.25 * m_sim.meshing().cell);
            const ON_3dPoint at = m_sim.dragging() ? m_sim.solver().positions()[size_t(m_sim.solver().grabs().empty() ? 0 : m_sim.solver().grabs()[0].particle)]
                                                   : m_downRay.from;
            double t0 = 0, t1 = 0;
            m_downRay.ClosestPointTo(at, &t0);
            ray.ClosestPointTo(at, &t1);
            if (m_downRay.PointAt(t0).DistanceTo(ray.PointAt(t1)) > tol) m_moved = true;
            if (m_sim.dragging()) {
                m_sim.drag(ray);
                m_playing = true;
            }
            return cont(prompt());
        }
        // Up: a click that hardly moved pins the cloth there; a drag lets go.
        const bool wasDragging = m_sim.dragging();
        m_sim.release();
        if (!m_moved && wasDragging) {
            ON_UUID piece;
            ON_3dPoint at;
            if (m_sim.pin(ray, radius, &piece, &at)) {
                m_pins.push_back({piece, at});
                m_playing = true;
                return cont(prompt(), "Pinned there (kept on the piece when the cloth is kept).");
            }
        }
        return cont(prompt());
    }

    Step finish(CommandContext& ctx)
    {
        // Not at rest yet: run on to rest first (at most 60 s).
        if (!m_sim.solver().atRest()) {
            nodes::physics::RunLimit l;
            l.steps = 200000;
            l.seconds = 60;
            m_sim.run(l);
        }
        const std::vector<ObjectId> made = applyClothResult(ctx.doc, m_sim, m_pins);
        if (made.empty()) return cont(prompt(), "The cloth could not be added.");
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, "Cloth kept: " + std::to_string(made.size()) + " meshes on the 布料 layer; " + m_sim.status().line() + "."};
    }

    ClothRunOptions m_o;
    ClothSim m_sim;
    bool m_playing = true;
    std::string m_asking;
    std::vector<std::pair<ON_UUID, ON_3dPoint>> m_pins;
    ON_Line m_downRay;
    bool m_moved = false;
    double m_pixel = 0;
    const Document* m_doc = nullptr;
    long long m_changes = 0;  // counts the inputs (a reset or new parameters show at once)
    mutable long long m_stamp = -1;
    mutable std::vector<Preview::Mesh> m_shown;
    mutable ClothStatus m_status;
};

}  // namespace dn

DN_COMMAND("ClothSim", dn::ClothSimCommand())

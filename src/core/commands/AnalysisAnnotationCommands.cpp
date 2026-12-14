// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, analysis_annotation card (docs/commands/analysis_annotation.md): Audit, Audit3dmFile, Bounce, EMap, EMapOff,
// Hydrostatics, DimCreaseAngle, Dot0 ... Dot9 and Percentage (the one-shot snap itself is in core/OneShotSnap.cpp; the
// command only answers when no point is being asked for).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Annotation.h"
#include "core/Audit.h"
#include "core/Bounce.h"
#include "core/Command.h"
#include "core/CreaseAngle.h"
#include "core/Dimension.h"
#include "core/Hydrostatics.h"
#include "core/Meshing.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// "name=value" or "name": the option typed, by a prefix of its name.
bool isOption(const std::string& typed, const char* name, std::string* value = nullptr)
{
    std::string t = lower(typed);
    std::string v;
    if (const size_t eq = t.find('='); eq != std::string::npos) v = t.substr(eq + 1), t.resize(eq);
    const std::string n = lower(name);
    if (t.empty() || n.rfind(t, 0) != 0) return false;
    if (value) *value = v;
    return true;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

std::optional<ON_3dPoint> pointFrom(const CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

// A report: in the text window when there is one (the first line on the command line too), else all on the command line.
Step report(CommandContext& ctx, const char* title, const AuditReport& r)
{
    if (ctx.showText && ctx.windows()) {  // card 39M2c: through MCP / scripts all on the command line
        ctx.showText(title, r.text());
        return done(r.summary);
    }
    return done(r.text());
}

// The document's unit as written after numbers ("mm").
std::string unitWord(const Document& doc)
{
    const std::string s = lengthText(doc, 1.0, 0);
    const size_t sp = s.rfind(' ');
    return sp == std::string::npos ? std::string() : s.substr(sp + 1);
}

// ---------------------------------------------------------------- Audit

class AuditCommand : public Command {
public:
    const char* name() const override { return "Audit"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override { return report(ctx, "Audit", auditDocument(ctx.doc)); }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---------------------------------------------------------------- Audit3dmFile

class Audit3dmFileCommand : public Command {
public:
    const char* name() const override { return "Audit3dmFile"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return audit(ctx, args);
        if (ctx.askModelFile && ctx.windows()) {
            const auto path = ctx.askModelFile();
            if (!path) return cancelled();
            return audit(ctx, *path);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind != Input::Kind::Text || in.text.empty()) return cancelled();
        return audit(ctx, in.text);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Name of the .3dm file to audit";
        p.noSnap = true;
        return p;
    }
    static Step audit(CommandContext& ctx, std::string path)
    {
        if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
        return report(ctx, "Audit3dmFile", audit3dmFile(path));
    }
};

// ---------------------------------------------------------------- Bounce

class BounceCommand : public Command {
public:
    const char* name() const override { return "Bounce"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return takeSelection(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            std::string v;
            if (isOption(in.text, "MaxBounces", &v)) {
                if (v.empty()) return cont(prompt(), "Type MaxBounces=<number>.");
                const int n = std::atoi(v.c_str());
                if (n < 1 || n > 10000) return cont(prompt(), "MaxBounces goes from 1 to 10000.");
                m_max = n;
                return cont(prompt());
            }
        }
        if (m_stage == Stage::Select) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select surfaces, polysurfaces or meshes, then press Enter.");
            return takeSelection(ctx);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        if (m_stage == Stage::Start) {
            m_start = *p;
            m_stage = Stage::Direction;
            return cont(prompt());
        }
        if (p->DistanceTo(m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The direction point must differ from the start.");
        const BounceResult r = run(*p);
        ON_Polyline pl;
        for (const ON_3dPoint& q : r.path) pl.Append(q);
        const ObjectId id = ctx.doc.add(ON_PolylineCurve(pl));
        if (id) {
            ctx.doc.clearSelection();
            ctx.doc.setSelection({id});
        }
        if (r.hits == 0) return done("Bounce: the ray hits nothing; the line is drawn as it goes.");
        return done("Bounce: " + std::to_string(r.hits) + (r.hits == 1 ? " hit" : " hits") + ", path length " +
                    lengthText(ctx.doc, r.length) + ".");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::Direction && cursor.IsValid() && cursor.DistanceTo(m_start) > 0) {
            const BounceResult r = run(cursor);
            pv.shapes.push_back(r.path);
            pv.markers.push_back(m_start);
            for (size_t i = 1; i + 1 < r.path.size(); ++i) pv.dots.push_back(r.path[i]);
            pv.readout = std::to_string(r.hits) + (r.hits == 1 ? " hit" : " hits");
        }
        return pv;
    }

private:
    enum class Stage { Select, Start, Direction };
    Stage m_stage = Stage::Select;
    int m_max = 20;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint;
    BounceTargets m_targets;

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select surfaces, polysurfaces and meshes to bounce off. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes;
        } else {
            p.text = m_stage == Stage::Start ? "Start of the ray" : "Direction of the ray";
            if (m_stage == Stage::Direction) p.orthoFrom = m_start;
        }
        p.options = {{"MaxBounces", std::to_string(m_max)}};
        return p;
    }
    Step takeSelection(CommandContext& ctx)
    {
        size_t skipped = 0;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get())))
                m_targets.add(*o->geometry);
            else
                ++skipped;
        if (m_targets.empty()) return cancelled("Bounce: select surfaces, polysurfaces or meshes.");
        ctx.doc.clearSelection();
        m_stage = Stage::Start;
        return cont(prompt(), skipped ? std::to_string(skipped) + " object(s) skipped: not a surface or mesh." : std::string());
    }
    BounceResult run(const ON_3dPoint& toward) const
    {
        const ON_BoundingBox box = m_targets.box();
        double tail = box.IsValid() ? box.Diagonal().Length() : 100.0;
        tail = std::max(tail, m_start.DistanceTo(toward));
        return bounce(m_targets, m_start, toward - m_start, m_max, tail);
    }
};

// ---------------------------------------------------------------- EMap, EMapOff

const char* const kEMapStyles[2] = {"Studio", "Horizon"};

class EMapCommand : public Command {
public:
    const char* name() const override { return "EMap"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) style(ctx, args);
        if (!ctx.doc.selected().empty()) return turnOn(ctx);
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (!style(ctx, in.text)) return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
            return cont(prompt(ctx));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select objects in a viewport, then press Enter.");
        if (ctx.doc.selected().empty()) return cancelled();
        return turnOn(ctx);
    }

private:
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Select surfaces, polysurfaces and meshes for the environment map. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes;
        p.options = {{"Style", kEMapStyles[std::clamp(ctx.doc.emapStyle(), 0, 1)]}};
        return p;
    }
    // "Style", "Style=Horizon", "Horizon": true when taken.
    static bool style(CommandContext& ctx, const std::string& typed)
    {
        std::string v;
        if (isOption(typed, "Style", &v)) {
            if (v.empty()) ctx.doc.setEMapStyle((ctx.doc.emapStyle() + 1) % 2);
            else if (isOption(v, "Studio")) ctx.doc.setEMapStyle(0);
            else if (isOption(v, "Horizon")) ctx.doc.setEMapStyle(1);
            else return false;
            return true;
        }
        if (isOption(typed, "Studio")) return ctx.doc.setEMapStyle(0), true;
        if (isOption(typed, "Horizon")) return ctx.doc.setEMapStyle(1), true;
        return false;
    }
    static Step turnOn(CommandContext& ctx)
    {
        size_t on = 0, skipped = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (o && (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()))) ctx.doc.setEMap(id, true), ++on;
            else ++skipped;
        }
        ctx.doc.clearSelection();
        std::string msg = "EMap on for " + std::to_string(on) + (on == 1 ? " object." : " objects.");
        if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " skipped: not a surface or mesh.";
        return {on ? Step::State::Done : Step::State::Cancelled, {}, msg};
    }
};

class EMapOffCommand : public Command {
public:
    const char* name() const override { return "EMapOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const size_t n = ctx.doc.objectsWithEMap().size();  // card 39M2a: said, so the answer is not empty
        ctx.doc.allEMapOff();
        return {Step::State::Done, {}, n ? "EMap off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had EMap on.")};
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---------------------------------------------------------------- Hydrostatics

class HydrostaticsCommand : public Command {
public:
    const char* name() const override { return "Hydrostatics"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return takeSelection(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_hulls.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select closed polysurfaces or meshes, then press Enter.");
            return takeSelection(ctx);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        double level = 0;
        if (in.kind == Input::Kind::Text) {
            char* end = nullptr;
            level = std::strtod(in.text.c_str(), &end);
            if (!end || *end != 0) {
                const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
                if (!p) return cont(prompt(), "Type the height of the water (a Z value), or pick a point.");
                level = p->z;
            }
        } else if (in.kind == Input::Kind::Point) {
            level = in.point.z;
        } else {
            return cont(prompt());
        }
        const HydrostaticsResult r = hydrostatics(m_hulls, level);
        const std::string text = hydrostaticsText(r, unitWord(ctx.doc));
        if (!r.ok) return cont(prompt(), text);
        if (ctx.showText && ctx.windows()) {  // card 39M2c
            ctx.showText("Hydrostatics", text);
            return done("Hydrostatics: volume " + lengthText(ctx.doc, r.volume) + "³ below z = " + lengthText(ctx.doc, level) + ".");
        }
        return done(text);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_hulls.empty() || !cursor.IsValid()) return pv;
        const HydrostaticsResult r = hydrostatics(m_hulls, cursor.z);
        for (const auto& seg : r.waterline) pv.shapes.push_back(seg);
        if (r.ok) {
            pv.markers.push_back(r.buoyancy);
            pv.readout = "z = " + lengthText(ctx.doc, cursor.z) + ", volume " + lengthText(ctx.doc, r.volume) + "³";
        }
        return pv;
    }

private:
    std::vector<ON_Mesh> m_hulls;
    ON_BoundingBox m_box;

    Prompt prompt() const
    {
        Prompt p;
        if (m_hulls.empty()) {
            p.text = "Select closed polysurfaces or meshes (the hull). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes;
            return p;
        }
        p.text = "Height of the water (pick a point or type a Z value)";
        // The cursor runs up and down a line through the hull's middle, so any view gives a height.
        const ON_3dPoint c = m_box.Center();
        p.constrainTo = ON_Line(ON_3dPoint(c.x, c.y, m_box.m_min.z), ON_3dPoint(c.x, c.y, m_box.m_max.z));
        return p;
    }
    Step takeSelection(CommandContext& ctx)
    {
        size_t open = 0, other = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Geometry* g = o ? o->geometry.get() : nullptr;
            if (const auto* b = ON_Brep::Cast(g)) {
                if (!b->IsSolid()) ++open;
                else m_hulls.push_back(closedMesh(*b, meshQuality(*b, 2)));
            } else if (const auto* m = ON_Mesh::Cast(g)) {
                if (!m->IsClosed()) ++open;
                else m_hulls.push_back(*m);
            } else {
                ++other;
            }
        }
        for (const ON_Mesh& m : m_hulls) m_box.Union(m.BoundingBox());
        std::string msg;
        if (open) msg += std::to_string(open) + " open object(s) skipped: close them first (Cap, FillMeshHoles). ";
        if (other) msg += std::to_string(other) + " object(s) skipped: not a polysurface or mesh.";
        if (m_hulls.empty()) return cancelled(msg.empty() ? "Hydrostatics: select a closed hull." : msg);
        ctx.doc.clearSelection();
        return cont(prompt(), msg);
    }
};

// ---------------------------------------------------------------- DimCreaseAngle

class DimCreaseAngleCommand : public Command {
public:
    const char* name() const override { return "DimCreaseAngle"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_crease) {
            if (in.kind != Input::Kind::Edge) return cont(prompt(), "Pick an edge of a polysurface.");
            const Object* o = ctx.doc.find(in.object);
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b) return cont(prompt(), "Pick an edge of a polysurface.");
            std::string why;
            m_crease = creaseAt(*b, in.part, in.point, why);
            if (!m_crease) return cont(prompt(), why);
            return cont(prompt(), "Crease angle " + angleText(m_crease->angle) + ".");
        }
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick where the dimension's arc goes.");
        auto d = creaseDimension(*m_crease, *p);
        if (!d) return cont(prompt(), "Pick a point off the edge.");
        const ObjectId id = ctx.doc.add(*d);
        if (id) {
            ctx.doc.clearSelection();
            ctx.doc.setSelection({id});
        }
        return done();
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_crease || !cursor.IsValid()) return pv;
        if (auto d = creaseDimension(*m_crease, cursor)) {
            const DimDrawing dr = anyDimensionDrawing(*d, defaultDimStyle());
            for (const auto& l : dr.lines) pv.shapes.push_back(l);
            for (const auto& a : dr.arrows) pv.shapes.push_back({a[0], a[1], a[2], a[0]});
            pv.readout = dr.text;
        }
        pv.markers.push_back(m_crease->at);
        return pv;
    }

private:
    std::optional<CreaseAt> m_crease;

    Prompt prompt() const
    {
        Prompt p;
        if (!m_crease) {
            p.text = "Edge of a polysurface to dimension the crease angle of";
            p.pickEdges = true;
        } else {
            p.text = "Dimension arc location";
        }
        return p;
    }
    static std::string angleText(double deg)
    {
        char b[32];
        std::snprintf(b, sizeof b, "%.2f°", deg);
        return b;
    }
};

// ---------------------------------------------------------------- Dot0 ... Dot9

class DotNumberCommand : public Command {
public:
    explicit DotNumberCommand(int n) : m_text(std::to_string(n)), m_name("Dot" + m_text) {}
    const char* name() const override { return m_name.c_str(); }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            if (m_made.empty()) return cancelled();
            ctx.doc.clearSelection();
            ctx.doc.setSelection(m_made);
            return done(std::to_string(m_made.size()) + (m_made.size() == 1 ? " dot \"" : " dots \"") + m_text + "\" added.");
        }
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        if (auto d = makeDot(*p, m_text))
            if (const ObjectId id = ctx.doc.add(*d)) m_made.push_back(id);
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (cursor.IsValid()) pv.labels.emplace_back(cursor, m_text);
        return pv;
    }

private:
    std::string m_text, m_name;
    std::vector<ObjectId> m_made;

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Point for dot \"" + m_text + "\" (Enter when done)";
        return p;
    }
};

// ---------------------------------------------------------------- Percentage (outside a point prompt)

class PercentageCommand : public Command {
public:
    const char* name() const override { return "Percentage"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        return done("Percentage: only while picking a point (a one-shot snap: pick a curve, then a percentage along it).");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Audit", dn::AuditCommand())
DN_COMMAND("Audit3dmFile", dn::Audit3dmFileCommand())
DN_COMMAND("Bounce", dn::BounceCommand())
DN_COMMAND("EMap", dn::EMapCommand())
DN_COMMAND("EMapOff", dn::EMapOffCommand())
DN_COMMAND("Hydrostatics", dn::HydrostaticsCommand())
DN_COMMAND("DimCreaseAngle", dn::DimCreaseAngleCommand())
DN_COMMAND("Dot0", dn::DotNumberCommand(0))
DN_COMMAND("Dot1", dn::DotNumberCommand(1))
DN_COMMAND("Dot2", dn::DotNumberCommand(2))
DN_COMMAND("Dot3", dn::DotNumberCommand(3))
DN_COMMAND("Dot4", dn::DotNumberCommand(4))
DN_COMMAND("Dot5", dn::DotNumberCommand(5))
DN_COMMAND("Dot6", dn::DotNumberCommand(6))
DN_COMMAND("Dot7", dn::DotNumberCommand(7))
DN_COMMAND("Dot8", dn::DotNumberCommand(8))
DN_COMMAND("Dot9", dn::DotNumberCommand(9))
DN_COMMAND("Percentage", dn::PercentageCommand())

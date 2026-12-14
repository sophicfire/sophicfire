// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): ScaleKeep (resize while chosen parts keep their size),
// Balance (centre of mass, does it stand, how does it hang) and ScaleTo (scale to a target weight, volume, area,
// footprint or length). Scale=Auto|Jewelry|Product|Sculpture|Architecture gives the defaults (data/scales.json): the
// parts kept by name, whether heights are kept, the material, Balance's rule. Lengths are in the model's units.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Jewelry.h"
#include "core/PointInput.h"
#include "core/Units.h"
#include "core/commands/ScaleToolCommands.h"

namespace dn::scaletools {
namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Axes: Auto (the scale's: plan only where heights are kept), All, XY (plan), XZ, YZ.
struct AxesChoice {
    std::string word = "Auto";
    bool set(const std::string& v)
    {
        const std::string t = lowerWord(v);
        for (const char* w : {"Auto", "All", "XY", "XZ", "YZ"})
            if (t == lowerWord(w)) return word = w, true;
        if (t == "plan") return word = "XY", true;
        return false;
    }
    // The factors along x, y, z for one factor f.
    void factors(double f, bool keepHeights, double& fx, double& fy, double& fz) const
    {
        const std::string w = word == "Auto" ? (keepHeights ? "XY" : "All") : word;
        fx = (w == "All" || w == "XY" || w == "XZ") ? f : 1;
        fy = (w == "All" || w == "XY" || w == "YZ") ? f : 1;
        fz = (w == "All" || w == "XZ" || w == "YZ") ? f : 1;
    }
    int axes(bool keepHeights) const
    {
        const std::string w = word == "Auto" ? (keepHeights ? "XY" : "All") : word;
        return w == "All" ? 3 : 2;
    }
};

// The objects transformed in place (frames with them), one undo step with the command.
void transformAll(Document& doc, const std::vector<ObjectId>& ids, const std::vector<ON_Xform>& xfs)
{
    for (size_t i = 0; i < ids.size() && i < xfs.size(); ++i) {
        const Object* o = doc.find(ids[i]);
        if (!o || !o->geometry) continue;
        if (auto g = transformed(*o->geometry, xfs[i])) doc.replace(ids[i], *g, &xfs[i]);
    }
}

// A circle among the objects (a ring's inner circle): its id and circle.
std::optional<std::pair<ObjectId, ON_Circle>> circleAmong(const Document& doc, const std::vector<ObjectId>& ids)
{
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (const auto* a = ON_ArcCurve::Cast(c); a && a->IsCircle()) return std::make_pair(id, ON_Circle(a->m_arc.Plane(), a->m_arc.Radius()));
        ON_Arc arc;
        if (c && c->IsClosed() && c->IsArc(nullptr, &arc, std::max(doc.absoluteTolerance(), 1e-9)) && arc.IsCircle()) return std::make_pair(id, ON_Circle(arc));
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- ScaleKeep

std::string& keepScale()
{
    static std::string s = "Auto";
    return s;
}

class ScaleKeepCommand : public ScaleToolCommand {
public:
    ScaleKeepCommand() { addNum("Factor", "Scale factor", 0, true); }
    const char* name() const override { return "ScaleKeep"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        if (!ctx.doc.selected().empty()) {
            m_objects = ctx.doc.selected();
            ctx.doc.clearSelection();
            m_stage = Stage::Keep;
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        // A point typed as x,y,z (MCP's send_input text=) while one is asked for.
        if (m_stage == Stage::Base && m_asking.empty() && in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                m_base = *p;
                return make(ctx);
            }
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (m_stage == Stage::Base && in.kind == Input::Kind::Point) {
            m_base = in.point;
            return make(ctx);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        switch (m_stage) {
        case Stage::Objects:
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return cancelled("Nothing selected to resize.");
            ctx.doc.clearSelection();
            m_stage = Stage::Keep;
            return cont(prompt());
        case Stage::Keep:
            for (ObjectId id : ctx.doc.selected()) {
                m_kept.push_back(id);
                if (std::find(m_objects.begin(), m_objects.end(), id) == m_objects.end()) m_objects.push_back(id);
            }
            ctx.doc.clearSelection();
            if (m_basePick) {
                m_stage = Stage::Base;
                return cont(prompt());
            }
            return make(ctx);
        case Stage::Base: return make(ctx);  // Enter: the automatic base
        }
        return cont(prompt());
    }

private:
    enum class Stage { Objects, Keep, Base };
    Stage m_stage = Stage::Objects;
    std::vector<ObjectId> m_objects, m_kept;
    AxesChoice m_axes;
    bool m_named = true, m_basePick = false;
    std::string m_ringSize;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;

    std::string& scaleSetting() const override { return keepScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Axes", "KeepNamed", "Base", "RingSize"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name == "Axes") {
            if (value.empty()) return m_asking = "Axes", true;
            if (!m_axes.set(value)) return m_why = "Axes: Auto (the scale's), All, XY (plan), XZ or YZ.", true;
            return true;
        }
        if (name == "KeepNamed") return m_named = value.empty() ? !m_named : lowerWord(value) == "yes", true;
        if (name == "Base") {
            const std::string v = lowerWord(value);
            m_basePick = v.empty() ? !m_basePick : v == "pick";
            return true;
        }
        if (name == "RingSize") {
            if (value.empty()) return m_asking = "RingSize", true;
            m_ringSize = value;
            return true;
        }
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Axes", m_axes.word, {"Auto", "All", "XY", "XZ", "YZ"}},
                {"KeepNamed", m_named ? "Yes" : "No", {"Yes", "No"}},
                {"Base", m_basePick ? "Pick" : "Auto", {"Auto", "Pick"}},
                {"RingSize", m_ringSize.empty() ? "None" : m_ringSize}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Axes" ? "Axes (Auto, All, XY, XZ or YZ)"
                     : m_asking == "RingSize" ? "New ring size (US 9, or a standard and size: EU:59, UK:N)"
                                              : askingText();
            return p;
        }
        switch (m_stage) {
        case Stage::Objects:
            p.text = "Select the objects to resize. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Keep:
            p.text = "Select the parts that keep their size (parts named for the scale are kept already). Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Base: p.text = "Point to scale from (Enter: the base of the objects)"; break;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_objects);
        if (!box.IsValid()) return cancelled("Nothing to resize.");
        const double diag = box.Diagonal().Length();
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        // The base: picked; a ring's circle's centre; else the middle of the box's bottom in the construction plane.
        ON_Plane base = ctx.cplane;
        double f = num("Factor", 0);
        const auto circle = circleAmong(ctx.doc, m_objects);
        std::string ringWords;
        if (!m_ringSize.empty()) {
            if (!circle) return cancelled("RingSize needs the ring's inner circle among the objects (RingSize makes one).");
            std::string standard = "US", size = m_ringSize;
            if (const auto colon = m_ringSize.find(':'); colon != std::string::npos) standard = m_ringSize.substr(0, colon), size = m_ringSize.substr(colon + 1);
            const auto rs = ringSize(standard, size);
            if (!rs) return cancelled("No ring size " + size + " in the " + standard + " standard.");
            const double d = rs->diameter * mmToDoc(ctx.doc);
            f = d / (2 * circle->second.Radius());
            ringWords = " to " + standard + " " + rs->size + " (" + numText(rs->diameter, 2) + " mm inside)";
        }
        if (!(f > 0)) return cancelled("Give Factor= (or RingSize= with the ring's inner circle among the objects).");
        // Kept: picked, and (KeepNamed) named for the scale.
        std::vector<bool> keep(m_objects.size(), false);
        int named = 0;
        std::vector<ObjectId> scaled;
        for (size_t i = 0; i < m_objects.size(); ++i) {
            if (std::find(m_kept.begin(), m_kept.end(), m_objects[i]) != m_kept.end()) keep[i] = true;
            else if (m_named)
                if (const Object* o = ctx.doc.find(m_objects[i]); o && nameHasWord(o->name, sc.keepNames)) keep[i] = true, ++named;
            // A ring's circle is the reference: it scales.
            if (circle && m_objects[i] == circle->first) keep[i] = false;
            if (!keep[i]) scaled.push_back(m_objects[i]);
        }
        double fx = f, fy = f, fz = f;
        if (circle && m_axes.word == "Auto" && !m_basePick) {
            // A ring: scaled in the circle's plane round its centre; its width along the finger stays.
            base = circle->second.Plane();
            fz = 1;
        } else {
            m_axes.factors(f, sc.keepHeights, fx, fy, fz);
            // The middle of the bottom of what scales (kept parts hanging below, bolts say, do not count).
            const ON_BoundingBox sbox = scaled.empty() ? box : objectsBox(ctx.doc, scaled);
            ON_3dPoint o = sbox.Center();
            double zMin = ON_DBL_MAX;
            for (int i = 0; i < 8; ++i) zMin = std::min(zMin, (sbox.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1) - ctx.cplane.origin) * ctx.cplane.zaxis);
            o = o - ctx.cplane.zaxis * ((o - ctx.cplane.origin) * ctx.cplane.zaxis - zMin);
            base.origin = m_base.IsValid() ? m_base : o;
            base.UpdateEquation();
        }
        const ON_Xform S = axesScale(base, fx, fy, fz);
        std::vector<std::vector<ON_3dPoint>> pts;
        std::vector<std::vector<std::shared_ptr<const ON_Geometry>>> parts;
        std::vector<std::vector<const ON_Geometry*>> geoms;
        for (ObjectId id : m_objects) {
            pts.push_back(objectPoints(ctx.doc, id, 3000));
            parts.push_back(objectParts(ctx.doc, id));
            geoms.emplace_back();
            for (const auto& g : parts.back()) geoms.back().push_back(g.get());
        }
        const auto xfs = scaleKeeping(pts, geoms, keep, S);
        transformAll(ctx.doc, m_objects, xfs);
        ctx.doc.setSelection(m_objects);
        const size_t kept = size_t(std::count(keep.begin(), keep.end(), true));
        std::string axes = fz == 1 && fx == fy && fx != 1 ? (circle ? " in the ring's plane" : " in plan (heights kept)") : fx == fy && fy == fz ? "" : " (" + numText(fx, 3) + ", " + numText(fy, 3) + ", " + numText(fz, 3) + ")";
        std::string sizes;
        if (sc.keepHeights && fz == 1 && !sc.keep.empty()) {
            sizes = " Heights stay: ";
            for (size_t i = 0; i < sc.keep.size(); ++i)
                sizes += (i ? ", " : "") + sc.keep[i].name + " " + numText(sc.keep[i].value * scales::toModel(sc, ctx.doc)) + " " + unitsShort(ctx.doc.units());
            sizes += ".";
        }
        return done(count(m_objects.size() - kept, "object", "objects") + " scaled by " + numText(f, 4) + axes + ringWords + ", " +
                    count(kept, "part", "parts") + " kept at their size and moved with it" + (named ? " (" + std::to_string(named) + " by name)" : "") +
                    ". " + scaleWords(sc, guessed, diag, ctx.doc.units()) + "." + sizes);
    }
};

// ---------------------------------------------------------------- Balance

std::string& balanceScale()
{
    static std::string s = "Auto";
    return s;
}

class BalanceCommand : public ScaleToolCommand {
public:
    BalanceCommand() { addNum("Density", "Density (g/cm3)", 0, true); }
    const char* name() const override { return "Balance"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        if (!ctx.doc.selected().empty()) {
            m_objects = ctx.doc.selected();
            ctx.doc.clearSelection();
            if (wantsPoint()) {
                m_stage = Stage::Hang;
                return cont(prompt(), m_why);
            }
            if (!ctx.optionsWaiting) return make(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            m_stage = Stage::Done;
            return cont(p, m_why);
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_stage == Stage::Hang && m_asking.empty() && in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                m_hang = *p;
                return make(ctx);
            }
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (m_stage == Stage::Hang && in.kind == Input::Kind::Point) {
            m_hang = in.point;
            return make(ctx);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Objects) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return cancelled("Nothing selected.");
            ctx.doc.clearSelection();
        }
        // HangFrom=Pick (given now, or after the objects: options typed with the command's name arrive after its start).
        if (m_stage != Stage::Hang && wantsPoint()) {
            m_stage = Stage::Hang;
            return cont(prompt());
        }
        return make(ctx);
    }

private:
    enum class Stage { Objects, Hang, Done };
    Stage m_stage = Stage::Objects;
    std::vector<ObjectId> m_objects;
    std::string m_mode = "Auto";  // Auto (the scale's), Stand, Hang
    bool m_hangPick = false, m_apply = false, m_marks = true;
    ON_3dPoint m_hang = ON_3dPoint::UnsetPoint;

    bool wantsPoint() const { return m_hangPick && m_mode != "Stand"; }
    std::string& scaleSetting() const override { return balanceScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Mode", "HangFrom", "Apply", "Marks"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        const std::string v = lowerWord(value);
        if (name == "Mode") {
            if (v.empty()) return m_asking = "Mode", true;
            if (v == "auto" || v == "stand" || v == "hang") return m_mode = v == "auto" ? "Auto" : v == "stand" ? "Stand" : "Hang", true;
            return m_why = "Mode: Auto (the scale's), Stand or Hang.", true;
        }
        if (name == "HangFrom") return m_hangPick = v.empty() ? !m_hangPick : v == "pick", true;
        if (name == "Apply") return m_apply = v.empty() ? !m_apply : v == "yes", true;
        if (name == "Marks") return m_marks = v.empty() ? !m_marks : v == "yes", true;
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Mode", m_mode, {"Auto", "Stand", "Hang"}},
                {"HangFrom", m_hangPick ? "Pick" : "Top", {"Top", "Pick"}},
                {"Apply", m_apply ? "Yes" : "No", {"Yes", "No"}},
                {"Marks", m_marks ? "Yes" : "No", {"Yes", "No"}}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = m_asking == "Mode" ? "Mode (Auto, Stand or Hang)" : askingText(), p;
        if (m_stage == Stage::Objects) {
            p.text = "Select the objects to balance (closed solids). Press Enter when done";
            p.selectObjects = true;
        } else if (m_stage == Stage::Hang) {
            p.text = "Point it hangs from (a bail's hole, a hook); Enter: the top of its box";
        } else {
            p.text = "Press Enter to balance";
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_objects);
        if (!box.IsValid()) return cancelled("Nothing to balance.");
        const double diag = box.Diagonal().Length();
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double density = num("Density", sc.density);
        const double modelToCm = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Centimeters);
        std::vector<MassPart> parts;
        std::vector<ON_3dPoint> pts;
        int open = 0;
        for (ObjectId id : m_objects) {
            MassPart m;
            if (objectVolume(ctx.doc, id, m.volume, m.centroid)) {
                m.density = objectDensity(ctx.doc, id, density);
                parts.push_back(m);
            } else {
                ++open;
            }
            for (const auto& p : objectPoints(ctx.doc, id, 4000)) pts.push_back(p);
        }
        if (parts.empty()) return cancelled("Balance needs closed solids (none of these encloses a volume).");
        const bool hang = m_mode == "Hang" || (m_mode == "Auto" && sc.balance == "hangs");
        const std::string u = " " + unitsShort(ctx.doc.units());
        BalanceResult r;
        if (hang) {
            ON_3dPoint h = m_hang;
            if (!h.IsValid()) {
                // The top of its box, over the middle.
                h = box.Center() + ctx.cplane.zaxis * (0.5 * std::abs((box.m_max - box.m_min) * ctx.cplane.zaxis));
                double best = -ON_DBL_MAX;
                for (const auto& p : pts)
                    if (const double z = (p - ctx.cplane.origin) * ctx.cplane.zaxis; z > best) best = z, h = p;
            }
            r = hanging(parts, h, -ctx.cplane.zaxis, modelToCm);
        } else {
            const double contact = std::max(ctx.doc.absoluteTolerance() * 2, 0.002 * diag);
            r = standing(parts, pts, ctx.cplane, contact, modelToCm);
        }
        // Marks: the centre of mass, the plumb line, the support's outline.
        std::vector<ObjectId> marks;
        if (m_marks) {
            if (const ObjectId id = ctx.doc.add(ON_Point(r.com))) ctx.doc.setObjectName(id, "Balance / centre of mass"), marks.push_back(id);
            if (hang) {
                if (const ObjectId id = ctx.doc.add(ON_LineCurve(r.hang, r.com))) ctx.doc.setObjectName(id, "Balance / hang line"), marks.push_back(id);
            } else {
                double zmin = ON_DBL_MAX;
                for (const auto& p : pts) zmin = std::min(zmin, (p - ctx.cplane.origin) * ctx.cplane.zaxis);
                const ON_3dPoint foot = r.com - ctx.cplane.zaxis * ((r.com - ctx.cplane.origin) * ctx.cplane.zaxis - zmin);
                if (r.com.DistanceTo(foot) > 1e-12)
                    if (const ObjectId id = ctx.doc.add(ON_LineCurve(r.com, foot))) ctx.doc.setObjectName(id, "Balance / plumb line"), marks.push_back(id);
                if (r.support.size() >= 3) {
                    ON_3dPointArray poly;
                    for (const auto& q : r.support) poly.Append(ctx.cplane.PointAt(q.x, q.y) + ctx.cplane.zaxis * zmin);
                    poly.Append(poly[0]);
                    if (const ObjectId id = ctx.doc.add(ON_PolylineCurve(poly))) ctx.doc.setObjectName(id, "Balance / support"), marks.push_back(id);
                }
            }
        }
        if (hang && m_apply) {
            transformAll(ctx.doc, m_objects, std::vector<ON_Xform>(m_objects.size(), r.pose));
            for (ObjectId id : marks)
                if (const Object* o = ctx.doc.find(id); o && o->name == "Balance / centre of mass") transformAll(ctx.doc, {id}, {r.pose});
        }
        ctx.doc.setSelection(m_objects);
        const double weight = scales::gramsToWeightUnit(sc, r.mass);
        std::string msg = "Centre of mass at " + numText(r.com.x, 3) + "," + numText(r.com.y, 3) + "," + numText(r.com.z, 3) + "; weight " +
                          numText(weight, 3) + " " + sc.weightUnit + " (" + (density == sc.density ? sc.material + ", " : std::string()) +
                          numText(density, 3) + " g/cm3). ";
        bool ok = true;
        if (hang) {
            msg += "Hanging from " + numText(r.hang.x, 3) + "," + numText(r.hang.y, 3) + "," + numText(r.hang.z, 3) + " it turns " + numText(r.tilt, 1) +
                   " degrees from the way it is drawn" + (m_apply ? " (turned so)." : ".");
            if (sc.maxTilt > 0) ok = r.tilt <= sc.maxTilt;
        } else {
            msg += r.stands ? "It stands: the centre is " + numText(r.margin, 3) + u + " inside its support (" + numText(100 * r.ratio, 0) +
                                  "% of the support's " + numText(r.width, 3) + u + " across that way), " + numText(r.height, 3) + u +
                                  " up; it tips over past " + numText(r.tipAngle, 1) + " degrees."
                            : "It falls: the centre is " + numText(-r.margin, 3) + u + " outside its support" +
                                  (r.support.size() < 3 ? " (it touches the ground only at a point or a line)." : ".");
            ok = r.stands && r.ratio >= sc.minMarginRatio - 1e-9 && r.tipAngle >= sc.minTipAngle - 1e-9;
        }
        msg += " " + scaleWords(sc, guessed, diag, ctx.doc.units()) + ": " + sc.balanceRule + " - " + (ok ? "met." : "NOT met.");
        if (open) msg += " " + count(size_t(open), "object is", "objects are") + " not closed and not counted.";
        return done(msg);
    }
};

// ---------------------------------------------------------------- ScaleTo

std::string& toScale()
{
    static std::string s = "Auto";
    return s;
}
Target& toTarget()
{
    static Target t = Target::Weight;
    return t;
}

class ScaleToCommand : public ScaleToolCommand {
public:
    ScaleToCommand()
    {
        addNum("Value", "Target value (weight in the scale's unit, volume, area or length in the model's)", 0, true);
        addNum("Density", "Density (g/cm3)", 0, true);
    }
    const char* name() const override { return "ScaleTo"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        Prompt p = prompt();
        if (!ctx.doc.selected().empty()) {
            if (!ctx.optionsWaiting && given("Value")) return make(ctx, ctx.doc.selected());
            p.enterAfterOptions = true;
        }
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind == Input::Kind::Enter) {
            const auto sel = ctx.doc.selected();
            if (sel.empty()) return cancelled("Nothing selected.");
            if (!given("Value")) return m_asking = "Value", cont(prompt());
            return make(ctx, sel);
        }
        return cont(prompt());
    }

private:
    AxesChoice m_axes;
    std::string& scaleSetting() const override { return toScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Target", "Axes"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name == "Target") {
            if (value.empty()) return m_asking = "Target", true;
            const auto t = targetNamed(value);
            if (!t) return m_why = "Target: Weight, Volume (or Material), Area, Footprint or Length.", true;
            return toTarget() = *t, true;
        }
        if (name == "Axes") {
            if (value.empty()) return m_asking = "Axes", true;
            if (!m_axes.set(value)) return m_why = "Axes: Auto, All, XY (plan), XZ or YZ.", true;
            return true;
        }
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Target", targetName(toTarget()), {"Weight", "Volume", "Area", "Footprint", "Length"}},
                {"Axes", m_axes.word, {"Auto", "All", "XY", "XZ", "YZ"}}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Target" ? "Target (Weight, Volume, Area, Footprint or Length)" : m_asking == "Axes" ? "Axes (Auto, All, XY, XZ or YZ)" : askingText();
            return p;
        }
        p.text = "Select the objects to scale to the target. Press Enter when done";
        p.selectObjects = true;
        p.options = promptOptions();
        return p;
    }
    // The measure now (weight in g, volume, area, footprint, length in model units).
    double measure(const Document& doc, const std::vector<ObjectId>& ids, Target t, double density, const ON_Plane& plane, bool& closed) const
    {
        closed = true;
        const double modelToCm = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Centimeters);
        double v = 0, w = 0, a = 0;
        std::vector<ON_3dPoint> pts;
        for (ObjectId id : ids) {
            double vol = 0;
            ON_3dPoint c;
            if (objectVolume(doc, id, vol, c)) v += vol, w += vol * std::pow(modelToCm, 3) * objectDensity(doc, id, density);
            else closed = false;
            if (t == Target::Area) a += objectArea(doc, id);
            if (t == Target::Footprint || t == Target::Length)
                for (const auto& p : objectPoints(doc, id, 3000)) pts.push_back(p);
        }
        switch (t) {
        case Target::Weight: return w;
        case Target::Volume: return v;
        case Target::Area: return a;
        case Target::Footprint: return footprintArea(pts, plane);
        case Target::Length: {
            const ON_BoundingBox box = objectsBox(doc, ids);
            const ON_3dVector d = box.m_max - box.m_min;
            return std::max({d.x, d.y, d.z});
        }
        }
        return 0;
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, ids);
        if (!box.IsValid()) return cancelled("Nothing to scale.");
        const double diag = box.Diagonal().Length();
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const Target t = toTarget();
        const double density = num("Density", sc.density);
        bool closed = true;
        const double now = measure(ctx.doc, ids, t, density, ctx.cplane, closed);
        // The target: weight in the scale's unit (to grams), the rest in the model's units.
        double target = num("Value", 0);
        if (t == Target::Weight) target = target * (sc.weightUnit == "kg" ? 1000 : sc.weightUnit == "t" ? 1e6 : 1);
        if (!(now > 0)) return cancelled(std::string("They have no ") + lowerWord(targetName(t)) + (t == Target::Weight || t == Target::Volume ? " (closed solids are needed)." : "."));
        // How the measure goes with the factor: weight and volume as the scaled axes' count, footprint as those in plan, area 2.
        const int n = m_axes.axes(false);
        double fx = 1, fy = 1, fz = 1;
        m_axes.factors(2, false, fx, fy, fz);
        const int inPlan = (fx != 1) + (fy != 1);
        const double power = t == Target::Weight || t == Target::Volume ? n : t == Target::Footprint ? inPlan : t == Target::Area ? 2 : 1;
        double f = factorFor(now, target, power);
        if (!(f > 0)) return cancelled("That target cannot be reached by scaling (in plan, the footprint only; along one axis, no area).");
        // The base: the middle of the box's bottom.
        ON_Plane base = ctx.cplane;
        ON_3dPoint o = box.Center();
        double zMin = ON_DBL_MAX;
        for (int i = 0; i < 8; ++i) zMin = std::min(zMin, (box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1) - ctx.cplane.origin) * ctx.cplane.zaxis);
        base.origin = o - ctx.cplane.zaxis * ((o - ctx.cplane.origin) * ctx.cplane.zaxis - zMin);
        base.UpdateEquation();
        auto apply = [&](double factor) {
            double ax = 1, ay = 1, az = 1;
            m_axes.factors(factor, false, ax, ay, az);
            transformAll(ctx.doc, ids, std::vector<ON_Xform>(ids.size(), axesScale(base, ax, ay, az)));
        };
        apply(f);
        // Area under unequal axes is not a power: a few corrections on the real thing.
        double after = measure(ctx.doc, ids, t, density, ctx.cplane, closed);
        for (int it = 0; it < 4 && after > 0 && std::abs(after - target) > 1e-6 * target; ++it) {
            const double more = factorFor(after, target, power);
            apply(more);
            f *= more;
            after = measure(ctx.doc, ids, t, density, ctx.cplane, closed);
        }
        ctx.doc.setSelection(ids);
        const std::string u = unitsShort(ctx.doc.units());
        auto words = [&](double v) {
            switch (t) {
            case Target::Weight: return numText(scales::gramsToWeightUnit(sc, v), 4) + " " + sc.weightUnit;
            case Target::Volume: return numText(v, 4) + " " + u + "3";
            case Target::Area:
            case Target::Footprint: return numText(v, 4) + " " + u + "2";
            case Target::Length: return numText(v, 4) + " " + u;
            }
            return numText(v);
        };
        return done("Scaled by " + numText(f, 5) + (n == 3 ? "" : " (" + m_axes.word + ")") + ": " + lowerWord(targetName(t)) + " " + words(now) + " -> " +
                    words(after) + (t == Target::Weight ? " (" + sc.material + ", " + numText(density, 3) + " g/cm3)" : "") + ". " +
                    scaleWords(sc, guessed, diag, ctx.doc.units()) + "." + (closed ? "" : " Some objects are not closed: their volume is not counted."));
    }
};

}  // namespace
}  // namespace dn::scaletools

DN_COMMAND("ScaleKeep", dn::scaletools::ScaleKeepCommand())
DN_COMMAND("Balance", dn::scaletools::BalanceCommand())
DN_COMMAND("ScaleTo", dn::scaletools::ScaleToCommand())

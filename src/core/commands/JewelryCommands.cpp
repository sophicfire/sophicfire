// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RingSize, RingShank, Gem, GemOnSurface, GemsOnCurve, GemCutter, GemReport and MetalWeight (docs/commands/jewelry.md,
// batch 18, step one): DNURBS's own jewelry commands. Sizes are typed in millimetres; the geometry is made in the file's
// unit (a file not in millimetres is said once at the start of each command).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/CountLimit.h"
#include "core/CurveMath.h"
#include "core/History.h"
#include "core/Jewelry.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string num(double v, int decimals = 3)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
// The unit warning before a message (or alone).
std::string withWarning(const Document& doc, const std::string& msg)
{
    const std::string w = jewelryUnitWarning(doc);
    if (w.empty()) return msg;
    return msg.empty() ? w : w + " " + msg;
}

std::vector<ObjectId> selectedWhere(const Document& doc, const std::function<bool(const ON_Geometry&)>& want)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && want(*o->geometry)) ids.push_back(id);
    return ids;
}
bool isGem(const ON_Geometry& g) { return gemOf(g).has_value(); }

// A circle the curve is (an arc curve's own plane, so its y axis is the top of the ring).
std::optional<ON_Circle> circleOf(const ON_Geometry& g, double tol)
{
    if (const auto* a = ON_ArcCurve::Cast(&g); a && a->IsCircle()) return ON_Circle(a->m_arc.Plane(), a->m_arc.Radius());
    const auto* c = ON_Curve::Cast(&g);
    ON_Arc arc;
    if (c && c->IsClosed() && c->IsArc(nullptr, &arc, tol) && arc.IsCircle()) return ON_Circle(arc.Plane(), arc.Radius());
    return std::nullopt;
}

// ---------------------------------------------------------------- settings kept while the program runs

struct RingSettings {
    std::string standard = "US";
    std::string size = "7";
    double diameter = 0;  // mm, when typed instead of a size
};
RingSettings& ringSettings()
{
    static RingSettings s;
    return s;
}
ShankSpec& shankSettings()
{
    static ShankSpec s;
    return s;
}
GemSpec& gemSettings()
{
    static GemSpec s = standardGem(GemCut::Round, 5);
    return s;
}

// The inside diameter and the name of the ring the settings give; nothing (with why) when the size is not in the table.
std::optional<std::pair<double, std::string>> ringFromSettings(std::string* why)
{
    const RingSettings& r = ringSettings();
    if (r.diameter > 0) return std::make_pair(r.diameter, "\xC3\x98 " + num(r.diameter, 2) + " mm");
    const auto e = ringSize(r.standard, r.size);
    if (!e) {
        if (why) *why = "No size " + r.size + " in the " + r.standard + " table.";
        return std::nullopt;
    }
    return std::make_pair(e->diameter, r.standard + " " + e->size);
}

// RingSize's options: Standard, Size, Diameter. True when taken.
bool ringOption(const std::string& text, std::string& asking, std::string& why)
{
    const auto [name, value] = splitOption(text);
    RingSettings& r = ringSettings();
    if (isOption(name, "Standard")) {
        if (value.empty()) return asking = "Standard", true;
        const RingSizeStandard* st = ringSizeStandard(value);
        if (!st) {
            why = "Standards: US, EU, UK, JP, HK, CN.";
            return true;
        }
        r.standard = st->id;
        if (!ringSize(r.standard, r.size)) {
            // Keep about the same ring in the new table.
            const auto old = ringFromSettings(nullptr);
            const double d = r.diameter > 0 ? r.diameter : 17.3;
            if (const auto e = nearestRingSize(r.standard, old ? old->first : d)) r.size = e->size;
        }
        return true;
    }
    if (isOption(name, "Size")) {
        if (value.empty()) return asking = "Size", true;
        if (!ringSize(r.standard, value)) {
            why = "No size " + value + " in the " + r.standard + " table.";
            return true;
        }
        r.size = value, r.diameter = 0;
        return true;
    }
    if (isOption(name, "Diameter")) {
        if (value.empty()) return asking = "Diameter", true;
        const auto v = parseNumber(value);
        if (!v || *v <= 0) {
            why = "The diameter must be above nothing.";
            return true;
        }
        r.diameter = *v;
        return true;
    }
    return false;
}

std::vector<OptionState> ringOptions()
{
    const RingSettings& r = ringSettings();
    return {{"Standard", r.standard}, {"Size", r.diameter > 0 ? std::string("-") : r.size},
            {"Diameter", r.diameter > 0 ? num(r.diameter, 2) : std::string("Table")}};
}

ObjectId addRingCircle(CommandContext& ctx, const ON_3dPoint& center, double diameter, const std::string& name)
{
    ON_Plane pl = ctx.cplane;
    pl.origin = center;
    pl.UpdateEquation();
    const ON_ArcCurve circle(ON_Circle(pl, 0.5 * diameter * mmToDoc(ctx.doc)));
    const ObjectId id = ctx.doc.add(circle);
    if (id) ctx.doc.setObjectName(id, name);
    return id;
}

// ---------------------------------------------------------------- RingSize

class RingSizeCommand : public Command {
public:
    const char* name() const override { return "RingSize"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        std::string why;
        for (std::string w; words >> w;) ringOption(w, m_asking, why);
        const auto circles = selectedWhere(ctx.doc, [&](const ON_Geometry& g) { return circleOf(g, ctx.doc.absoluteTolerance()).has_value(); });
        if (circles.size() == 1) m_resize = circles[0];
        return cont(prompt(), withWarning(ctx.doc, why));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        std::string why;
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            ringOption(o + "=" + in.text, m_asking, why);
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_resize) return resize(ctx);
            return cancelled();
        }
        if (in.kind == Input::Kind::Text) {
            if (ringOption(in.text, m_asking, why)) return cont(prompt(), why);
            // A bare size ("7", "N1/2") in the current table.
            if (ringSize(ringSettings().standard, in.text)) {
                ringSettings().size = in.text, ringSettings().diameter = 0;
                if (m_resize) return resize(ctx);
                return cont(prompt(), "Size " + ringSettings().standard + " " + in.text + ".");
            }
        }
        if (m_resize) return cont(prompt(), "Type a size, or press Enter to change the selected ring.");
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        const auto ring = ringFromSettings(&why);
        if (!ring) return cont(prompt(), why);
        if (!addRingCircle(ctx, *p, ring->first, ring->second)) return cancelled("The circle could not be made.");
        return done(ring->second + ": inside diameter " + num(ring->first, 2) + " mm, circumference " + num(ring->first * ON_PI, 2) + " mm.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_resize || !cursor.IsValid() || !m_asking.empty()) return pv;
        const auto ring = ringFromSettings(nullptr);
        if (!ring) return pv;
        ON_Plane pl = ctx.cplane;
        pl.origin = cursor;
        pv.guides.push_back(circleGuide(cursor, pl.zaxis, pl.xaxis, 0.5 * ring->first * mmToDoc(ctx.doc)));
        pv.readout = ring->second + "  \xC3\x98 " + num(ring->first, 2) + " mm";
        return pv;
    }

private:
    std::string m_asking;
    ObjectId m_resize = 0;

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Standard" ? "Ring size standard (US, EU, UK, JP, HK, CN)"
                     : m_asking == "Size"   ? "Ring size in the " + ringSettings().standard + " table"
                                            : "Inside diameter (mm)";
            return p;
        }
        p.text = m_resize ? "New size for the selected ring. Press Enter to apply" : "Center of the ring";
        p.options = ringOptions();
        return p;
    }
    Step resize(CommandContext& ctx)
    {
        std::string why;
        const auto ring = ringFromSettings(&why);
        if (!ring) return cont(prompt(), why);
        const Object* o = ctx.doc.find(m_resize);
        const auto c = o && o->geometry ? circleOf(*o->geometry, ctx.doc.absoluteTolerance()) : std::nullopt;
        if (!c) return cancelled("The ring is gone.");
        const ON_ArcCurve circle(ON_Circle(c->Plane(), 0.5 * ring->first * mmToDoc(ctx.doc)));
        if (!ctx.doc.replace(m_resize, circle)) return cancelled("The circle could not be changed.");
        ctx.doc.setObjectName(m_resize, ring->second);
        return done("Ring now " + ring->second + ": inside diameter " + num(ring->first, 2) + " mm.");
    }
};

// ---------------------------------------------------------------- RingShank

std::string profileList() { return "D, Flat, Round, Knife, Square or Curve"; }

// History (docs/commands/history.md): the shank again round its circle (and from its section curve) as they are now.
std::vector<std::unique_ptr<ON_Geometry>> shankAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double tol,
                                                     std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    if (parents.empty() || !parents[0]) { why = "the inner circle is gone"; return out; }
    const auto circle = circleOf(*parents[0], tol);
    if (!circle) { why = "the inner circle is no longer a circle"; return out; }
    ShankSpec s;
    s.profile = ShankProfile(int(h.value("profile", 0)));
    s.width = h.value("width", 3), s.thickness = h.value("thickness", 1.8);
    s.topWidth = h.value("topWidth", 0), s.topThickness = h.value("topThickness", 0);
    const ON_Curve* custom = parents.size() > 1 ? ON_Curve::Cast(parents[1]) : nullptr;
    auto b = ringShank(*circle, s, h.value("scale", 1), custom, nullptr, why);
    if (b) out.push_back(std::move(b));
    return out;
}

class RingShankCommand : public Command {
public:
    const char* name() const override { return "RingShank"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        const auto circles = selectedWhere(ctx.doc, [&](const ON_Geometry& g) { return circleOf(g, ctx.doc.absoluteTolerance()).has_value(); });
        if (circles.size() == 1) m_circle = circles[0];
        return cont(prompt(), withWarning(ctx.doc, ""));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            if (!option(o + "=" + in.text)) return cont(prompt(), m_why);
            return cont(prompt(), m_why);
        }
        if (m_wantSection) {  // Profile=Curve: the section curve
            if (in.kind == Input::Kind::Curve && in.object) {
                const Object* o = ctx.doc.find(in.object);
                if (!o || !ON_Curve::Cast(o->geometry.get()) || !ON_Curve::Cast(o->geometry.get())->IsClosed())
                    return cont(prompt(), "The section must be a closed curve.");
                m_section = in.object;
                m_wantSection = false;
                return m_circle ? make(ctx) : cont(prompt());
            }
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt(), "Pick a closed curve for the section.");
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Text && ringOption(in.text, m_asking, m_why)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) {
            if (!m_circle) return cancelled();
            return make(ctx);
        }
        if (!m_circle) {
            // A curve picked: the inner circle; a point: a new ring of the size in the settings.
            if (in.kind == Input::Kind::Curve && in.object) {
                const Object* o = ctx.doc.find(in.object);
                if (!o || !circleOf(*o->geometry, ctx.doc.absoluteTolerance())) return cont(prompt(), "That is not a circle.");
                m_circle = in.object;
                return cont(prompt());
            }
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p || !p->IsValid()) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            std::string why;
            const auto ring = ringFromSettings(&why);
            if (!ring) return cont(prompt(), why);
            m_circle = addRingCircle(ctx, *p, ring->first, ring->second);
            if (!m_circle) return cancelled("The circle could not be made.");
            m_madeCircle = ring->second + " circle made. ";
            return make(ctx);
        }
        return cont(prompt(), "Press Enter to make the shank, or change its options.");
    }

private:
    std::string m_asking, m_why;
    ObjectId m_circle = 0, m_section = 0;
    bool m_wantSection = false;
    std::string m_madeCircle;

    Prompt prompt() const
    {
        Prompt p;
        const ShankSpec& s = shankSettings();
        if (!m_asking.empty()) {
            p.text = m_asking == "Profile" ? "Section: " + profileList() : m_asking + " (mm" + (m_asking.rfind("Top", 0) == 0 ? ", 0: as at the bottom)" : ")");
            return p;
        }
        if (m_wantSection) {
            p.text = "Pick the section curve (a closed planar curve; fitted to Width x Thickness)";
            p.pickCurve = true;
            return p;
        }
        p.text = m_circle ? "Press Enter to make the shank" : "Select the inner circle, or a center for a new ring";
        if (!m_circle) p.pickCurve = true;
        p.options = {{"Profile", shankProfileName(s.profile)},
                     {"Width", num(s.width)},
                     {"Thickness", num(s.thickness)},
                     {"TopWidth", s.topWidth > 0 ? num(s.topWidth) : std::string("Same")},
                     {"TopThickness", s.topThickness > 0 ? num(s.topThickness) : std::string("Same")}};
        if (!m_circle)
            for (const auto& o : ringOptions()) p.options.push_back(o);
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        ShankSpec& s = shankSettings();
        if (isOption(name, "Profile")) {
            if (value.empty()) return m_asking = "Profile", true;
            const auto p = shankProfileNamed(value);
            if (!p) return m_why = "Sections: " + profileList() + ".", true;
            s.profile = *p;
            if (*p == ShankProfile::Curve && !m_section) m_wantSection = true;
            return true;
        }
        for (const char* o : {"Width", "Thickness", "TopWidth", "TopThickness"}) {
            if (!isOption(name, o) || (std::string(o) == "Width" && lower(name).size() < 1)) continue;
            // "T" alone is Thickness, "Top" needs more: take the first option the typed start fits exactly enough.
            if (std::string(o) == "Thickness" && lower(name).rfind("top", 0) == 0) continue;
            if (value.empty()) return m_asking = o, true;
            const auto v = parseNumber(value);
            const bool top = std::string(o).rfind("Top", 0) == 0;
            if (!v && top && isOption(value, "Same")) {
                (std::string(o) == "TopWidth" ? s.topWidth : s.topThickness) = 0;
                return true;
            }
            if (!v || *v < 0 || (!top && *v == 0)) return m_why = std::string(o) + " must be above nothing.", true;
            (std::string(o) == "Width" ? s.width : std::string(o) == "Thickness" ? s.thickness : std::string(o) == "TopWidth" ? s.topWidth : s.topThickness) = *v;
            return true;
        }
        return false;
    }
    Step make(CommandContext& ctx)
    {
        const ShankSpec& s = shankSettings();
        if (s.profile == ShankProfile::Curve && !m_section) {
            m_wantSection = true;
            return cont(prompt());
        }
        const Object* o = ctx.doc.find(m_circle);
        const auto circle = o && o->geometry ? circleOf(*o->geometry, ctx.doc.absoluteTolerance()) : std::nullopt;
        if (!circle) return cancelled("The inner circle is gone.");
        const ON_Curve* custom = nullptr;
        if (s.profile == ShankProfile::Curve)
            if (const Object* so = ctx.doc.find(m_section)) custom = ON_Curve::Cast(so->geometry.get());
        std::string why;
        const double k = mmToDoc(ctx.doc);
        auto b = ringShank(*circle, s, k, custom, nullptr, why);
        if (!b) return cont(prompt(), why);
        const ObjectId id = ctx.doc.add(*b);
        if (!id) return cancelled("The shank came out invalid.");
        ctx.doc.setSelection({id});
        HistoryRecord h;
        h.command = "RingShank";
        h.values = {{"profile", double(int(s.profile))}, {"width", s.width}, {"thickness", s.thickness},
                    {"topWidth", s.topWidth}, {"topThickness", s.topThickness}, {"scale", k}};
        std::vector<ObjectId> parents{m_circle};
        if (custom) parents.push_back(m_section);
        const bool recorded = recordHistory(ctx.doc, {id}, parents, h) > 0;
        std::string msg = m_madeCircle + std::string(shankProfileName(s.profile)) + " shank " + num(s.width) + " x " + num(s.thickness) + " mm";
        if (s.topWidth > 0 || s.topThickness > 0)
            msg += ", top " + num(s.topWidth > 0 ? s.topWidth : s.width) + " x " + num(s.topThickness > 0 ? s.topThickness : s.thickness) + " mm";
        return done(msg + "." + (recorded ? " History recorded." : ""));
    }
};

// ---------------------------------------------------------------- gem options (Gem, GemOnSurface, GemsOnCurve)

// Cut, Size, Length, Table, Crown, Girdle, Pavilion, Stone. True when taken (`why` says what was wrong).
bool gemOption(GemSpec& g, const std::string& text, std::string& asking, std::string& why)
{
    const auto [name, value] = splitOption(text);
    static const char* names[] = {"Cut", "Size", "Length", "Table", "Crown", "Girdle", "Pavilion", "Stone"};
    for (const char* o : names) {
        if (!isOption(name, o)) continue;
        if (value.empty()) return asking = o, true;
        std::string key = o;
        if (key == "Size") key = "Width";
        if (key == "Stone") key = "Material";
        const auto s = parseGemSpec(key + "=" + value, g, &why);
        if (s) g = *s, why.clear();
        return true;
    }
    // A bare cut name.
    if (text.find('=') == std::string::npos)
        if (const auto c = gemCutNamed(text)) {
            const std::string material = g.material;
            g = standardGem(*c, g.width);
            g.material = material.empty() ? "Diamond" : material;
            return true;
        }
    return false;
}

std::vector<OptionState> gemOptions(const GemSpec& g)
{
    return {{"Cut", gemCutName(g.cut)},   {"Size", num(g.width)},       {"Length", num(g.length)},
            {"Table", num(g.table, 2)},   {"Crown", num(g.crown, 3)},   {"Girdle", num(g.girdle, 3)},
            {"Pavilion", num(g.pavilion, 3)}, {"Stone", g.material}};
}

std::string askText(const std::string& asking)
{
    if (asking == "Cut") return "Cut (Round, Princess, Oval, Pear, Marquise, Emerald, Cushion, Heart, Baguette, Trillion, Asscher, Radiant)";
    if (asking == "Size") return "Gem width or diameter (mm)";
    if (asking == "Length") return "Gem length (mm)";
    if (asking == "Stone") return "Stone (Diamond, Ruby, Sapphire, Emerald, Moissanite ...)";
    if (asking == "SizeTo") return "Size of the last gem (mm; 0: all the same)";
    if (asking == "Gap") return "Gap between gems (mm)";
    if (asking == "Count") return "How many gems (0: as many as fit)";
    if (asking == "Depth") return "How far the girdle sits below the surface (mm)";
    return asking + " (fraction of the width)";
}

// The gem's girdle and table outlines, drawn as a preview at a frame.
void gemPreview(Preview& pv, const GemSpec& g, const ON_Plane& f, double k)
{
    for (double z : {gemGirdleTop(g), gemTableTop(g)}) {
        const double s = z == gemTableTop(g) ? g.table : 1;
        PreviewPolyline pl;
        for (const ON_2dPoint& q : gemOutline(g)) pl.push_back(f.PointAt(q.x * s * k, q.y * s * k) + f.zaxis * (z * k));
        if (!pl.empty()) pl.push_back(pl.front());
        pv.shapes.push_back(pl);
    }
    pv.markers.push_back(f.origin);
}

ObjectId addGem(Document& doc, const GemSpec& g, const ON_Plane& frame)
{
    auto b = gemBrep(g, frame, mmToDoc(doc));
    if (!b) return 0;
    return doc.add(*b, -1, &frame);
}

// ---------------------------------------------------------------- Gem

class GemCommand : public Command {
public:
    const char* name() const override { return "Gem"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        std::string why;
        for (std::string w; words >> w;) gemOption(gemSettings(), w, m_asking, why);
        return cont(prompt(), withWarning(ctx.doc, why));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        std::string why;
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            gemOption(gemSettings(), o + "=" + in.text, m_asking, why);
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text && gemOption(gemSettings(), in.text, m_asking, why)) return cont(prompt(), why);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        ON_Plane f = ctx.cplane;
        f.origin = *p;
        f.UpdateEquation();
        const ObjectId id = addGem(ctx.doc, gemSettings(), f);
        if (!id) return cancelled("A gem of that size and those proportions cannot be made.");
        ctx.doc.setSelection({id});
        return done(gemSpecText(gemSettings()) + ": " + num(gemCarats(gemSettings()), 3) + " ct.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid() || !m_asking.empty()) return pv;
        ON_Plane f = ctx.cplane;
        f.origin = cursor;
        gemPreview(pv, gemSettings(), f, mmToDoc(ctx.doc));
        return pv;
    }

private:
    std::string m_asking;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(m_asking), p;
        p.text = "Center of the gem (on the construction plane, table up)";
        p.options = gemOptions(gemSettings());
        return p;
    }
};

// ---------------------------------------------------------------- GemOnSurface

double& gemDepth()
{
    static double d = 0;
    return d;
}

class GemOnSurfaceCommand : public Command {
public:
    const char* name() const override { return "GemOnSurface"; }
    // Each gem is an undo step of its own when a person places them; card 39M2c: one step for the whole run when an AI
    // client or a script drives it (one call, one undo).
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // A gem selected: gems like it.
        const auto gems = selectedWhere(ctx.doc, isGem);
        if (!gems.empty())
            if (const auto info = gemOf(*ctx.doc.find(gems[0])->geometry)) gemSettings() = info->spec;
        std::istringstream words(args);
        std::string why;
        for (std::string w; words >> w;) option(w, why);
        ctx.doc.clearSelection();
        return cont(prompt(), withWarning(ctx.doc, why));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return m_placed ? done(std::to_string(m_placed) + " gem" + (m_placed == 1 ? "" : "s") + " placed.") : cancelled();
        }
        std::string why;
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text, why);
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Enter)
            return m_placed ? done(std::to_string(m_placed) + " gem" + (m_placed == 1 ? "" : "s") + " placed.") : cancelled();
        if (in.kind == Input::Kind::Text && option(in.text, why)) return cont(prompt(), why);
        ON_3dPoint at;
        ON_3dVector n;
        if (!frameFor(ctx, in, at, n)) return cont(prompt(), "Pick a point on a surface, polysurface, mesh or SubD.");
        const ON_Plane f = gemFrameAt(at, n, ctx.cplane.xaxis, gemDepth() * mmToDoc(ctx.doc));
        const ObjectId id = addGem(ctx.doc, gemSettings(), f);
        if (!id) return cont(prompt(), "A gem of that size and those proportions cannot be made.");
        if (ctx.windows()) {
            ctx.doc.endUndo();
            ctx.doc.beginUndo(name());
        }
        ++m_placed;
        return cont(prompt(), gemSpecText(gemSettings()) + " placed.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid() || !m_asking.empty() || !ctx.faceUnderCursor) return pv;
        const Object* o = ctx.doc.find(ctx.faceUnderCursor->first);
        ON_3dPoint at;
        ON_3dVector n;
        if (!o || !o->geometry || !faceFrame(*o->geometry, ctx.faceUnderCursor->second, cursor, at, n)) return pv;
        gemPreview(pv, gemSettings(), gemFrameAt(at, n, ctx.cplane.xaxis, gemDepth() * mmToDoc(ctx.doc)), mmToDoc(ctx.doc));
        return pv;
    }

private:
    std::string m_asking;
    int m_placed = 0;

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(m_asking), p;
        p.text = m_placed ? "Next point on a surface. Press Enter when done" : "Point on a surface, polysurface, mesh or SubD";
        p.faceUnderCursor = true;
        p.options = gemOptions(gemSettings());
        p.options.push_back({"Depth", num(gemDepth())});
        return p;
    }
    bool option(const std::string& text, std::string& why)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Depth")) {
            if (value.empty()) return m_asking = "Depth", true;
            const auto v = parseNumber(value);
            if (!v) return why = "The depth is a number (mm).", true;
            gemDepth() = *v;
            return true;
        }
        return gemOption(gemSettings(), text, m_asking, why);
    }
    // The face's own frame for a face picked, else the nearest surface point on any surface-like object.
    static bool faceFrame(const ON_Geometry& g, int face, const ON_3dPoint& p, ON_3dPoint& at, ON_3dVector& n)
    {
        const auto* b = ON_Brep::Cast(&g);
        if (b && face >= 0 && face < b->m_F.Count()) {
            ON_Brep one;
            std::unique_ptr<ON_Brep> f(b->DuplicateFace(face, false));
            if (f && surfaceFrameAt(*f, p, at, n)) {
                if (b->IsSolid() && b->SolidOrientation() < 0) n = -n;
                return true;
            }
        }
        return surfaceFrameAt(g, p, at, n);
    }
    bool frameFor(CommandContext& ctx, const Input& in, ON_3dPoint& at, ON_3dVector& n) const
    {
        if (in.kind == Input::Kind::Face && in.object)
            if (const Object* o = ctx.doc.find(in.object); o && o->geometry) return faceFrame(*o->geometry, in.part, in.point, at, n);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return false;
        // On the nearest surface-like object, if the point is on it.
        double best = ON_DBL_MAX;
        for (const Object& o : ctx.doc.objects()) {
            if (!o.geometry || !ctx.doc.isVisible(o) || isGem(*o.geometry)) continue;
            ON_3dPoint q;
            ON_3dVector m;
            if (!surfaceFrameAt(*o.geometry, *p, q, m)) continue;
            const double d = q.DistanceTo(*p);
            if (d < best) best = d, at = q, n = m;
        }
        const double k = mmToDoc(ctx.doc);
        return best < std::max(10 * ctx.doc.absoluteTolerance(), 0.05 * k);
    }
};

// ---------------------------------------------------------------- GemsOnCurve

struct RowSettings {
    double sizeTo = 0, gap = 0.2;
    int count = 0;
};
RowSettings& rowSettings()
{
    static RowSettings s;
    return s;
}

// The gems of a row along `curve`, standing on `surface` (null: square to the construction plane `up`).
std::vector<std::unique_ptr<ON_Geometry>> rowGems(const ON_Curve& curve, const ON_Geometry* surface, const GemSpec& g, const RowSettings& r,
                                                  double depthMm, double k, const ON_3dVector& up, int fixedCount = 0, std::string* why = nullptr)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const double length = arcLength(curve, curve.Domain().Min(), curve.Domain().Max());
    if (!(length > 0)) return out;
    // Card 58G: millimetre gems along a curve metres long (a metre model) are refused before the layout.
    const int wanted = fixedCount > 0 ? fixedCount : r.count;
    const double smallest = std::min(g.width, r.sizeTo > 0 ? r.sizeTo : g.width) + std::max(0.0, r.gap);
    if (std::string many = tooMany(wanted > 0 ? double(wanted) : length / std::max(1e-12, smallest * k), "gems", 1000); !many.empty()) {
        if (why) *why = many;
        return out;
    }
    const CurveLayout lay = layoutOnCurve(length, curve.IsClosed(), g.width, r.sizeTo > 0 ? r.sizeTo : g.width, r.gap,
                                          fixedCount > 0 ? fixedCount : r.count, k);
    const std::vector<double> ts = parametersAtLengths(curve, lay.at);
    for (size_t i = 0; i < lay.at.size() && i < ts.size(); ++i) {
        const double t = ts[i];
        const ON_3dPoint p = curve.PointAt(t);
        const ON_3dVector tan = curve.TangentAt(t);
        ON_3dPoint at = p;
        ON_3dVector n = up;
        if (surface) {
            ON_3dPoint q;
            ON_3dVector m;
            if (surfaceFrameAt(*surface, p, q, m)) at = q, n = m;
        }
        GemSpec gi = g;
        const double ratio = g.width > 0 ? g.length / g.width : 1;
        gi.width = lay.sizes[i], gi.length = lay.sizes[i] * ratio;
        // The gem's length across the row, its width along it (the curve runs across round gems either way).
        const ON_Plane f = gemFrameAt(at, n, tan, depthMm * k);
        if (auto b = gemBrep(gi, f, k)) out.push_back(std::move(b));
    }
    return out;
}

std::vector<std::unique_ptr<ON_Geometry>> rowAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double,
                                                   std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const ON_Curve* c = parents.empty() ? nullptr : ON_Curve::Cast(parents[0]);
    if (!c) { why = "the curve is gone"; return out; }
    GemSpec g = standardGem(GemCut(int(h.value("cut", 0))), h.value("width", 1), h.value("length", 1));
    g.table = h.value("table", g.table), g.crown = h.value("crown", g.crown), g.girdle = h.value("girdle", g.girdle);
    g.pavilion = h.value("pavilion", g.pavilion);
    RowSettings r;
    r.sizeTo = h.value("sizeTo", 0), r.gap = h.value("gap", 0.2);
    const ON_3dPoint up = h.point("up", ON_3dPoint(0, 0, 1));
    out = rowGems(*c, parents.size() > 1 ? parents[1] : nullptr, g, r, h.value("depth", 0), h.value("scale", 1), ON_3dVector(up),
                  int(h.value("count", 0)), &why);
    if (int(out.size()) != int(h.value("count", 0))) why = "the row no longer has room for its gems";
    return out;
}

class GemsOnCurveCommand : public Command {
public:
    const char* name() const override { return "GemsOnCurve"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto gems = selectedWhere(ctx.doc, isGem);
        if (!gems.empty())
            if (const auto info = gemOf(*ctx.doc.find(gems[0])->geometry)) gemSettings() = info->spec;
        std::istringstream words(args);
        std::string why;
        for (std::string w; words >> w;) option(w, why);
        const auto curves = selectedWhere(ctx.doc, [](const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; });
        if (curves.size() == 1) {
            m_curve = curves[0];
            ctx.doc.clearSelection();
        }
        return cont(prompt(), withWarning(ctx.doc, why));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        std::string why;
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text, why);
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Text && option(in.text, why)) return cont(prompt(), why);
        if (!m_curve) {
            if (in.kind == Input::Kind::Curve && in.object) {
                m_curve = in.object;
                ctx.doc.clearSelection();
                return cont(prompt());
            }
            if (in.kind == Input::Kind::Enter) {
                const auto curves = selectedWhere(ctx.doc, [](const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; });
                if (curves.size() != 1) return cancelled();
                m_curve = curves[0];
                ctx.doc.clearSelection();
                return cont(prompt());
            }
            return cont(prompt(), "Pick the curve the gems go along.");
        }
        if (in.kind == Input::Kind::Enter) return make(ctx);
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        const Object* o = ctx.doc.find(m_curve);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return pv;
        const double k = mmToDoc(ctx.doc);
        // Card 58G (item 4): a preview of hundreds of gems took gigabytes (a 10 m line in a metre model, 5 mm gems:
        // 1900 of them); past 300 the count is said, the gems are not drawn.
        const RowSettings& r = rowSettings();
        const double length = arcLength(*c, c->Domain().Min(), c->Domain().Max());
        const double pitch = (std::min(gemSettings().width, r.sizeTo > 0 ? r.sizeTo : gemSettings().width) + std::max(0.0, r.gap)) * k;
        const double estimate = r.count > 0 ? double(r.count) : pitch > 0 ? length / pitch : 0;
        if (estimate > 300) {
            pv.readout = "about " + std::to_string(int(std::min(estimate, 1e9))) + " gems: too many to preview" +
                         (estimate > 1000 ? " (more than 1000: Enter refuses; check the model's units)" : "");
            return pv;
        }
        auto gems = rowGems(*c, surfaceFor(ctx), gemSettings(), r, gemDepth(), k, ctx.cplane.zaxis);
        for (const auto& g : gems)
            if (const auto info = gemOf(*g)) gemPreview(pv, info->spec, info->frame, k);
        pv.readout = std::to_string(gems.size()) + " gems";
        return pv;
    }

private:
    std::string m_asking;
    ObjectId m_curve = 0;

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(m_asking), p;
        if (!m_curve) {
            p.text = "Pick the curve the gems go along";
            p.pickCurve = true;
        } else {
            p.text = "Select the surface under the curve (none: the nearest one). Press Enter to place the gems";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
        }
        const RowSettings& r = rowSettings();
        p.options = gemOptions(gemSettings());
        p.options.push_back({"SizeTo", r.sizeTo > 0 ? num(r.sizeTo) : std::string("Same")});
        p.options.push_back({"Gap", num(r.gap)});
        p.options.push_back({"Count", r.count > 0 ? std::to_string(r.count) : std::string("Auto")});
        p.options.push_back({"Depth", num(gemDepth())});
        return p;
    }
    bool option(const std::string& text, std::string& why)
    {
        const auto [name, value] = splitOption(text);
        RowSettings& r = rowSettings();
        for (const char* o : {"SizeTo", "Gap", "Count", "Depth"}) {
            if (!isOption(name, o) || (std::string(o) == "SizeTo" && lower(name).size() < 5)) continue;
            if (value.empty()) return m_asking = o, true;
            if (std::string(o) == "Count" && isOption(value, "Auto")) return r.count = 0, true;
            if (std::string(o) == "SizeTo" && isOption(value, "Same")) return r.sizeTo = 0, true;
            const auto v = parseNumber(value);
            if (!v || (*v < 0 && std::string(o) != "Depth")) return why = std::string(o) + " must be a number, not below nothing.", true;
            if (std::string(o) == "SizeTo") r.sizeTo = *v;
            else if (std::string(o) == "Gap") r.gap = *v;
            else if (std::string(o) == "Count") r.count = int(std::lround(*v));
            else gemDepth() = *v;
            return true;
        }
        return gemOption(gemSettings(), text, m_asking, why);
    }
    // The surface chosen, else the surface-like object nearest the curve's middle.
    const ON_Geometry* surfaceFor(const CommandContext& ctx, ObjectId* idOut = nullptr) const
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry && id != m_curve && !isGem(*o->geometry)) {
                if (idOut) *idOut = id;
                return o->geometry.get();
            }
        const Object* co = ctx.doc.find(m_curve);
        const auto* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
        if (!c) return nullptr;
        const ON_3dPoint mid = c->PointAt(c->Domain().Mid());
        const ON_Geometry* best = nullptr;
        double bestD = ON_DBL_MAX;
        for (const Object& o : ctx.doc.objects()) {
            if (!o.geometry || o.id == m_curve || !ctx.doc.isVisible(o) || isGem(*o.geometry)) continue;
            if (!ON_Brep::Cast(o.geometry.get()) && !ON_Mesh::Cast(o.geometry.get()) && !ON_SubD::Cast(o.geometry.get())) continue;
            ON_3dPoint q;
            ON_3dVector n;
            if (!surfaceFrameAt(*o.geometry, mid, q, n)) continue;
            const double d = q.DistanceTo(mid);
            if (d < bestD) bestD = d, best = o.geometry.get(), idOut ? *idOut = o.id : 0;
        }
        // Only a surface the curve lies on (or close to): otherwise the construction plane's up.
        const double k = mmToDoc(ctx.doc);
        return bestD < std::max(gemSettings().width, 1.0) * k ? best : nullptr;
    }
    Step make(CommandContext& ctx)
    {
        const Object* co = ctx.doc.find(m_curve);
        const auto* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
        if (!c) return cancelled("The curve is gone.");
        ObjectId surfaceId = 0;
        const ON_Geometry* surface = surfaceFor(ctx, &surfaceId);
        const double k = mmToDoc(ctx.doc);
        std::string why;
        auto gems = rowGems(*c, surface, gemSettings(), rowSettings(), gemDepth(), k, ctx.cplane.zaxis, 0, &why);
        if (gems.empty()) return cont(prompt(), why.empty() ? "Not even one gem fits on the curve." : withWarning(ctx.doc, why));
        std::vector<ObjectId> ids;
        for (const auto& g : gems) {
            const auto info = gemOf(*g);
            const ObjectId id = ctx.doc.add(*g, -1, info ? &info->frame : nullptr);
            if (id) ids.push_back(id);
        }
        ctx.doc.setSelection(ids);
        const GemSpec& g = gemSettings();
        const RowSettings& r = rowSettings();
        HistoryRecord h;
        h.command = "GemsOnCurve";
        h.values = {{"cut", double(int(g.cut))}, {"width", g.width},   {"length", g.length}, {"table", g.table},
                    {"crown", g.crown},           {"girdle", g.girdle}, {"pavilion", g.pavilion}, {"sizeTo", r.sizeTo},
                    {"gap", r.gap},               {"count", double(ids.size())}, {"depth", gemDepth()}, {"scale", k}};
        h.points = {{"up", ON_3dPoint(ctx.cplane.zaxis)}};
        std::vector<ObjectId> parents{m_curve};
        if (surfaceId) parents.push_back(surfaceId);
        const bool recorded = recordHistory(ctx.doc, ids, parents, h) > 0;
        double ct = 0;
        for (const auto& gm : gems)
            if (const auto info = gemOf(*gm)) ct += gemCarats(info->spec);
        return done(std::to_string(ids.size()) + " " + gemCutName(g.cut) + " gems along the curve, " + num(ct, 3) + " ct." +
                    (surface ? "" : " No surface under the curve: they stand square to the construction plane.") +
                    (recorded ? " History recorded." : ""));
    }
};

// ---------------------------------------------------------------- GemCutter

CutterSpec& cutterSettings()
{
    static CutterSpec s;
    return s;
}

std::vector<std::unique_ptr<ON_Geometry>> cutterAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double,
                                                      std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto info = parents.empty() || !parents[0] ? std::nullopt : gemOf(*parents[0]);
    if (!info) { why = "the gem is gone"; return out; }
    CutterSpec s;
    s.clearance = h.value("clearance", 0.05), s.above = h.value("above", 1), s.holeRatio = h.value("holeRatio", 0.5);
    s.throughDepth = h.value("through", 3);
    if (auto b = gemCutter(*info, s)) out.push_back(std::move(b));
    else why = "the cutter cannot be made";
    return out;
}

class GemCutterCommand : public Command {
public:
    const char* name() const override { return "GemCutter"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        return cont(prompt(), withWarning(ctx.doc, ""));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text);
            return cont(prompt(), m_why);
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) {
            const auto gems = selectedWhere(ctx.doc, isGem);
            if (gems.empty()) return cancelled("No gem selected.");
            return make(ctx, gems);
        }
        return cont(prompt());
    }

private:
    std::string m_asking, m_why;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "HoleRatio" ? "Through hole, as a fraction of the girdle" : m_asking + " (mm)";
            return p;
        }
        const CutterSpec& s = cutterSettings();
        p.text = "Select gems to make cutters for. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPolysurfaces;
        p.options = {{"Clearance", num(s.clearance)}, {"Above", num(s.above)}, {"HoleRatio", num(s.holeRatio, 2)}, {"Through", num(s.throughDepth)}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        CutterSpec& s = cutterSettings();
        for (const char* o : {"Clearance", "Above", "HoleRatio", "Through"}) {
            if (!isOption(name, o)) continue;
            if (value.empty()) return m_asking = o, true;
            const auto v = parseNumber(value);
            if (!v || *v < 0 || (std::string(o) == "HoleRatio" && (*v <= 0 || *v >= 1)))
                return m_why = std::string(o) + (std::string(o) == "HoleRatio" ? " must be between 0 and 1." : " must not be below nothing."), true;
            (std::string(o) == "Clearance" ? s.clearance : std::string(o) == "Above" ? s.above : std::string(o) == "HoleRatio" ? s.holeRatio : s.throughDepth) = *v;
            return true;
        }
        return false;
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& gems)
    {
        const CutterSpec& s = cutterSettings();
        std::vector<ObjectId> made;
        int recorded = 0;
        for (ObjectId g : gems) {
            const auto info = gemOf(*ctx.doc.find(g)->geometry);
            auto b = info ? gemCutter(*info, s) : nullptr;
            if (!b) continue;
            const ObjectId id = ctx.doc.add(*b);
            if (!id) continue;
            made.push_back(id);
            HistoryRecord h;
            h.command = "GemCutter";
            h.values = {{"clearance", s.clearance}, {"above", s.above}, {"holeRatio", s.holeRatio}, {"through", s.throughDepth}};
            recorded += recordHistory(ctx.doc, {id}, {g}, h);
        }
        if (made.empty()) return cancelled("No cutter could be made.");
        ctx.doc.setSelection(made);
        return done(std::to_string(made.size()) + " cutter" + (made.size() == 1 ? "" : "s") + " (clearance " + num(s.clearance) +
                    " mm): take them from the metal with BooleanDifference." + (recorded ? " History recorded." : ""));
    }
};

// ---------------------------------------------------------------- GemReport

double& reportDensity()
{
    static double d = 0;  // 0: each stone's own
    return d;
}

class GemReportCommand : public Command {
public:
    const char* name() const override { return "GemReport"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedWhere(ctx.doc, isGem).empty()) return report(ctx);
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text);
            return cont(prompt(), m_why);
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) return report(ctx);
        return cont(prompt());
    }

private:
    std::string m_asking, m_why, m_csv;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "CSV" ? "CSV file to save the report in" : "Density for every stone (g/cm3; 0: each stone's own)";
            return p;
        }
        p.text = "Select gems to report (none: every gem). Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPolysurfaces;
        p.options = {{"Density", reportDensity() > 0 ? num(reportDensity(), 2) : std::string("ByStone")},
                     {"CSV", m_csv.empty() ? std::string("No") : m_csv}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Density")) {
            if (value.empty()) return m_asking = "Density", true;
            if (isOption(value, "ByStone")) return reportDensity() = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v < 0) return m_why = "The density is in g/cm3, not below nothing.", true;
            reportDensity() = *v;
            return true;
        }
        if (isOption(name, "CSV")) {
            if (value.empty()) return m_asking = "CSV", true;
            m_csv = isOption(value, "No") ? std::string() : value;
            return true;
        }
        return false;
    }
    Step report(CommandContext& ctx)
    {
        auto ids = selectedWhere(ctx.doc, isGem);
        if (ids.empty())
            for (const Object& o : ctx.doc.objects())
                if (o.geometry && isGem(*o.geometry)) ids.push_back(o.id);
        if (ids.empty()) return cancelled("No gems in the model.");
        std::vector<GemSpec> specs;
        for (ObjectId id : ids) specs.push_back(gemOf(*ctx.doc.find(id)->geometry)->spec);
        const auto rows = gemReport(specs, reportDensity());
        const std::string text = gemReportText(rows);
        std::string msg = text;
        if (!m_csv.empty()) {
            std::ofstream out(m_csv, std::ios::binary);
            out << gemReportCsv(rows);
            msg += out ? "\nSaved to " + m_csv + "." : "\nThe CSV file could not be written: " + m_csv;
        }
        if (ctx.showText && ctx.windows()) ctx.showText("GemReport", text);
        return done(msg);
    }
};

// ---------------------------------------------------------------- MetalWeight

std::string& metalSetting()
{
    static std::string m = "18KY";
    return m;
}

class MetalWeightCommand : public Command {
public:
    const char* name() const override { return "MetalWeight"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        const std::string warn = withWarning(ctx.doc, m_why);
        if (!solids(ctx).empty()) {
            Step s = weigh(ctx);
            if (!warn.empty()) s.message = warn + "\n" + s.message;
            return s;
        }
        return cont(prompt(), warn);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text);
            return cont(prompt(), m_why);
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) {
            if (solids(ctx).empty()) return cancelled("No closed solid selected.");
            return weigh(ctx);
        }
        return cont(prompt());
    }

private:
    std::string m_asking, m_why;
    double m_density = 0;  // typed instead of a metal
    bool m_all = false;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            if (m_asking == "Metal") {
                std::string list;
                for (const auto& m : metalDensities()) list += (list.empty() ? "" : ", ") + m.id;
                p.text = "Metal (" + list + ")";
            } else {
                p.text = "Density (g/cm3)";
            }
            return p;
        }
        p.text = "Select closed solids to weigh. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
        p.options = {{"Metal", m_density > 0 ? std::string("Custom") : metalSetting()},
                     {"Density", m_density > 0 ? num(m_density, 3) : std::string("ByMetal")},
                     {"AllMetals", m_all ? "Yes" : "No"}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Metal")) {
            if (value.empty()) return m_asking = "Metal", true;
            const Density* d = findDensity(metalDensities(), value);
            if (!d) return m_why = "Unknown metal: " + value + ".", true;
            metalSetting() = d->id;
            m_density = 0;
            return true;
        }
        if (isOption(name, "Density")) {
            if (value.empty()) return m_asking = "Density", true;
            if (isOption(value, "ByMetal")) return m_density = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v <= 0) return m_why = "The density is in g/cm3, above nothing.", true;
            m_density = *v;
            return true;
        }
        if (isOption(name, "AllMetals")) {
            m_all = value.empty() ? !m_all : isOption(value, "Yes");
            return true;
        }
        // A metal named alone.
        if (const Density* d = findDensity(metalDensities(), text); d && text.find('=') == std::string::npos) {
            metalSetting() = d->id;
            m_density = 0;
            return true;
        }
        return false;
    }
    std::vector<std::pair<ObjectId, double>> solids(const CommandContext& ctx) const
    {
        std::vector<std::pair<ObjectId, double>> out;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            double mm3 = 0;
            if (o && o->geometry && solidVolumeMm3(ctx.doc, *o->geometry, mm3)) out.emplace_back(id, mm3);
        }
        return out;
    }
    Step weigh(CommandContext& ctx)
    {
        const auto list = solids(ctx);
        double total = 0;
        for (const auto& s : list) total += s.second;
        const Density* metal = findDensity(metalDensities(), metalSetting());
        const double density = m_density > 0 ? m_density : metal ? metal->density : 15.5;
        const std::string what = m_density > 0 ? "density " + num(density, 3) + " g/cm3" : (metal ? metal->name : "18K gold") + " (" + num(density, 3) + " g/cm3)";
        std::string msg;
        if (list.size() > 1)
            for (const auto& s : list) msg += "  " + num(s.second, 3) + " mm3: " + num(s.second / 1000 * density, 3) + " g\n";
        msg += "Volume " + num(total, 3) + " mm3 of " + what + ": " + num(total / 1000 * density, 3) + " g.";
        if (m_all) {
            msg += "\nIn other metals:";
            for (const auto& m : metalDensities()) msg += "\n  " + m.name + ": " + num(total / 1000 * m.density, 3) + " g";
        }
        if (ctx.showText && ctx.windows() && m_all) ctx.showText("MetalWeight", msg);
        return done(msg);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("RingSize", dn::RingSizeCommand())
DN_COMMAND("RingShank", dn::RingShankCommand())
DN_COMMAND("Gem", dn::GemCommand())
DN_COMMAND("GemOnSurface", dn::GemOnSurfaceCommand())
DN_COMMAND("GemsOnCurve", dn::GemsOnCurveCommand())
DN_COMMAND("GemCutter", dn::GemCutterCommand())
DN_COMMAND("GemReport", dn::GemReportCommand())
DN_COMMAND("MetalWeight", dn::MetalWeightCommand())
DN_HISTORY("RingShank", dn::shankAgain)
DN_HISTORY("GemsOnCurve", dn::rowAgain)
DN_HISTORY("GemCutter", dn::cutterAgain)

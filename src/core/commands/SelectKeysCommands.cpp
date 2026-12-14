// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by user text, by a region of control points, and the other selections of docs/commands/select_keys_more.md:
// SelKey, SelKeyValue, SelValue, SelControlPointRegion, Deselectconnectedpoints, SelLight, SelVolumePipe.
//
// User text is the key = value pairs an object carries: those on its attributes (Object::userStrings) and those on its
// geometry. Keys and values are compared without regard to case, * standing for any letters and ? for one. Like the
// other Sel commands these add to the selection (hidden and locked objects are passed over) and are no undo step.
#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/AreaSelect.h"
#include "core/Command.h"
#include "core/CurveMath.h"
#include "core/ControlPoints.h"
#include "core/PointInput.h"
#include "core/SelectKeys.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(static_cast<const char*>(s));
}

std::string countText(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

// The selectable objects passing `keep` added to the selection (with the groups they are in); what to say.
Step addWhere(Document& d, const std::function<bool(const Object&)>& keep, const std::string& what)
{
    std::vector<ObjectId> found;
    for (const Object& o : d.objects())
        if (d.isSelectable(o) && keep(o)) found.push_back(o.id);
    std::vector<ObjectId> fresh;
    for (ObjectId id : d.withGroups(found))
        if (const Object* o = d.find(id); o && d.isSelectable(*o) && !d.isSelected(id)) fresh.push_back(id);
    if (found.empty()) return done("No objects " + what + ".");
    if (fresh.empty()) return done("The objects " + what + " are already selected.");
    d.selectBatch(fresh);
    return done(countText(fresh.size()) + " added to the selection.");
}

// What the selectable objects carry, each key (or value) once whatever its case, for the command line's options.
std::vector<std::string> knownTexts(const Document& d, bool values, const std::string& ofKey = {})
{
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const Object& o : d.objects()) {
        if (!d.isSelectable(o)) continue;
        for (const auto& [k, v] : userTextOf(o)) {
            if (values && !ofKey.empty() && !userTextMatches(k, ofKey)) continue;
            ON_wString w = values ? v : k;
            if (w.IsEmpty()) continue;
            ON_wString low = w;
            low.MakeLowerOrdinal();
            if (!seen.insert(utf8(low)).second) continue;
            out.push_back(utf8(w));
        }
    }
    std::sort(out.begin(), out.end());
    if (out.size() > 16) out.resize(16);  // a long list helps nobody; typing still finds the rest
    return out;
}

enum class KeyKind { Key, KeyValue, Value };

class SelKeyCommand : public Command {
public:
    explicit SelKeyCommand(KeyKind k) : m_kind(k) {}
    const char* name() const override
    {
        return m_kind == KeyKind::Key ? "SelKey" : m_kind == KeyKind::KeyValue ? "SelKeyValue" : "SelValue";
    }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_key.reset();
        std::string a = trim(args);
        if (a.empty()) return cont(prompt(ctx));
        // SelKeyValue typed whole: "key=value".
        if (m_kind == KeyKind::KeyValue)
            if (const size_t eq = a.find('='); eq != std::string::npos) {
                m_key = trim(a.substr(0, eq));
                return take(ctx, trim(a.substr(eq + 1)));
            }
        return take(ctx, a);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Text || trim(in.text).empty()) return cont(prompt(ctx));
        return take(ctx, trim(in.text));
    }

private:
    KeyKind m_kind;
    std::optional<std::string> m_key;  // SelKeyValue: the key, once given

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const bool askingValue = m_kind == KeyKind::Value || (m_kind == KeyKind::KeyValue && m_key);
        if (askingValue) p.text = m_key ? "Value of \"" + *m_key + "\" to select (* and ? match any letters)" : "Value to select (* and ? match any letters)";
        else p.text = "Key to select (* and ? match any letters)";
        for (const std::string& t : knownTexts(ctx.doc, askingValue, m_key.value_or(std::string()))) p.options.push_back({t, {}});
        return p;
    }
    Step take(CommandContext& ctx, const std::string& text)
    {
        switch (m_kind) {
        case KeyKind::Key:
            return addWhere(
                ctx.doc,
                [&](const Object& o) {
                    for (const auto& kv : userTextOf(o))
                        if (userTextMatches(kv.first, text)) return true;
                    return false;
                },
                "with the key \"" + text + "\"");
        case KeyKind::Value:
            return addWhere(
                ctx.doc,
                [&](const Object& o) {
                    for (const auto& kv : userTextOf(o))
                        if (userTextMatches(kv.second, text)) return true;
                    return false;
                },
                "with a value \"" + text + "\"");
        case KeyKind::KeyValue:
            if (!m_key) {
                m_key = text;
                return cont(prompt(ctx));
            }
            const std::string key = *m_key;
            return addWhere(
                ctx.doc,
                [&](const Object& o) {
                    for (const auto& kv : userTextOf(o))
                        if (userTextMatches(kv.first, key) && userTextMatches(kv.second, text)) return true;
                    return false;
                },
                "with \"" + key + "\" = \"" + text + "\"");
        }
        return cancelled();
    }
};

std::string pointsText(size_t n) { return std::to_string(n) + (n == 1 ? " control point" : " control points"); }

// SelControlPointRegion: a surface's control points between two picked ones (a curve's too, card 77G).
class SelControlPointRegionCommand : public Command {
public:
    const char* name() const override { return "SelControlPointRegion"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_first = {0, -1};
        if (!anySurfaceShown(ctx.doc)) return done("No surface or curve shows its control points (PointsOn shows them).");
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const auto picked = controlPointOf(ctx.doc, in, ctx.cplane, ctx.lastPoint);
        if (!picked.first) return cont(prompt(), "Pick a shown control point of a surface or a curve.");
        const Object* o = ctx.doc.find(picked.first);
        int nu = 0, nv = 0;
        std::vector<int> index;
        // Card 77G: a curve's control points make a run (the points between the two, both included), as a surface's make
        // a rectangle of its grid.
        const bool curve = ON_Curve::Cast(o->geometry.get()) != nullptr;
        if (!curve && !controlPointGrid(*o->geometry, nu, nv, index))
            return cont(prompt(), "Only a surface's or a curve's control points make a region.");
        if (!m_first.first) {
            m_first = picked;
            return cont(prompt());
        }
        if (picked.first != m_first.first) return cont(prompt(), "Pick a control point of the same surface.");
        size_t added = 0;
        std::vector<int> region;
        if (curve)
            for (int i = std::min(m_first.second, picked.second); i <= std::max(m_first.second, picked.second); ++i) region.push_back(i);
        else region = controlPointRegion(*o->geometry, m_first.second, picked.second);
        for (int i : region)
            if (!ctx.doc.isPointHidden(picked.first, i) && !ctx.doc.isPointSelected(picked.first, i)) ctx.doc.selectPoint(picked.first, i, true), ++added;
        if (!added) return done("Those control points are already selected.");
        return done(pointsText(added) + " added to the selection.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (const Object* o = m_first.first ? ctx.doc.find(m_first.first) : nullptr) {
            const auto pts = controlPoints(*o->geometry);
            if (m_first.second < int(pts.size())) pv.markers.push_back(pts[size_t(m_first.second)]);
        }
        return pv;
    }

private:
    std::pair<ObjectId, int> m_first{0, -1};
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_first.first ? "Opposite corner control point of the region" : "First corner control point of the region";
        p.pickControlPoint = true;
        return p;
    }
    static bool anySurfaceShown(const Document& d)
    {
        int nu = 0, nv = 0;
        std::vector<int> index;
        for (ObjectId id : d.objectsWithPointsOn())
            if (ON_Curve::Cast(d.find(id)->geometry.get()) || controlPointGrid(*d.find(id)->geometry, nu, nv, index)) return true;
        return false;
    }
};

// Deselectconnectedpoints: the selected control points joined to the one picked taken out of the selection.
class DeselectConnectedPointsCommand : public Command {
public:
    const char* name() const override { return "Deselectconnectedpoints"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.hasSelectedPoints()) return done("No control points are selected.");
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const auto [id, index] = controlPointOf(ctx.doc, in, ctx.cplane, ctx.lastPoint);
        if (!id) return cont(prompt(), "Pick a selected control point.");
        if (!ctx.doc.isPointSelected(id, index)) return cont(prompt(), "That control point is not selected; pick a selected one.");
        const auto sel = ctx.doc.selectedPoints();
        const auto it = sel.find(id);
        const std::set<int> among(it->second.begin(), it->second.end());
        const std::vector<int> joined = connectedControlPoints(*ctx.doc.find(id)->geometry, index, among);
        for (int i : joined) ctx.doc.selectPoint(id, i, false);
        return done(pointsText(joined.size()) + " taken out of the selection.");
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Pick a selected control point: it and those joined to it are deselected";
        p.pickControlPoint = true;
        return p;
    }
};

// SelLight: every light. DNURBS has no lights of its own; those a file brings are kept (written back) but not shown, so
// there is nothing to pick.
class SelLightCommand : public Command {
public:
    const char* name() const override { return "SelLight"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        size_t lights = 0;
        for (const Object& o : ctx.doc.objects())
            if (ON_Light::Cast(o.geometry.get())) ++lights;
        if (!lights) return done("No lights.");
        return addWhere(ctx.doc, [](const Object& o) { return ON_Light::Cast(o.geometry.get()) != nullptr; },
                        "among the lights (" + std::to_string(lights) + " read from the file are kept but not shown in Sophicfire)");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// SelVolumePipe: the objects wholly inside the pipe round a curve.
class SelVolumePipeCommand : public Command {
public:
    const char* name() const override { return "SelVolumePipe"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        m_curve = 0;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(in.object) : nullptr;
            if (!o || !ON_Curve::Cast(o->geometry.get())) return cont(prompt(), "Pick a curve.");
            m_curve = ObjectId(in.object);
            return cont(prompt());
        }
        const Object* o = ctx.doc.find(m_curve);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cancelled("The curve is gone.");
        if (in.kind == Input::Kind::Enter) return finish(ctx, *c, m_radius);
        if (in.kind == Input::Kind::Text)
            if (auto r = parseNumber(in.text)) return finish(ctx, *c, *r);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Type a radius, or pick a point on the pipe's side.");
        return finish(ctx, *c, c->PointAt(closestParameter(*c, *p)).DistanceTo(*p));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        const Object* o = m_curve ? ctx.doc.find(m_curve) : nullptr;
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return pv;
        double r = m_radius;
        if (cursor.IsValid()) r = c->PointAt(closestParameter(*c, cursor)).DistanceTo(cursor);
        // Rings round the curve show the pipe.
        const ON_Interval dom = c->Domain();
        for (int k = 0; k <= 8; ++k) {
            const double s = dom.ParameterAt(k / 8.0);
            ON_3dVector tan = c->TangentAt(s);
            ON_3dVector u;
            if (!u.PerpendicularTo(tan) || !u.Unitize()) continue;
            ON_3dVector v = ON_CrossProduct(tan, u);
            v.Unitize();
            PreviewPolyline ring;
            for (int i = 0; i <= 32; ++i) {
                const double a = 2 * ON_PI * i / 32;
                ring.push_back(c->PointAt(s) + r * (std::cos(a) * u + std::sin(a) * v));
            }
            pv.guides.push_back(ring);
        }
        pv.highlight = true;
        return pv;
    }

private:
    ObjectId m_curve = 0;
    double m_radius = 1;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_curve) {
            p.text = "Select the curve the pipe goes along";
            p.pickCurve = true;
        } else {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", m_radius);
            p.text = std::string("Radius <") + buf + ">";
        }
        return p;
    }
    Step finish(CommandContext& ctx, const ON_Curve& c, double r)
    {
        if (!(r > 0)) return cont(prompt(), "The radius must be more than 0.");
        m_radius = r;
        const std::vector<ObjectId> found = pickInPipe(ctx.doc, c, r, {m_curve});
        const std::set<ObjectId> inside(found.begin(), found.end());
        return addWhere(ctx.doc, [&](const Object& o) { return inside.count(o.id) != 0; }, "wholly inside the pipe");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SelKey", dn::SelKeyCommand(dn::KeyKind::Key))
DN_COMMAND("SelKeyValue", dn::SelKeyCommand(dn::KeyKind::KeyValue))
DN_COMMAND("SelValue", dn::SelKeyCommand(dn::KeyKind::Value))
DN_COMMAND("SelControlPointRegion", dn::SelControlPointRegionCommand())
DN_COMMAND("Deselectconnectedpoints", dn::DeselectConnectedPointsCommand())
DN_COMMAND("SelVolumePipe", dn::SelVolumePipeCommand())
DN_COMMAND("SelLight", dn::SelLightCommand())

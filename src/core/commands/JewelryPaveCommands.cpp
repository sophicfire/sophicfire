// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pave, Prongs and Bezel (docs/commands/jewelry.md, batch 18, step two): DNURBS's own. Sizes are in millimetres; a file
// not in millimetres is said at the start and the geometry made to scale in its unit.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/History.h"
#include "core/Jewelry.h"
#include "core/JewelryPave.h"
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
std::string withWarning(const Document& doc, const std::string& msg)
{
    const std::string w = jewelryUnitWarning(doc);
    if (w.empty()) return msg;
    return msg.empty() ? w : w + " " + msg;
}
std::vector<ObjectId> selectedGems(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && gemOf(*o->geometry)) ids.push_back(id);
    return ids;
}

// A number option: "Name" asks, "Name=v" sets (v not below `min`; `autoWord` sets 0). True when it was this option.
bool numberOption(const std::string& text, const char* name, double& value, std::string& asking, std::string& why, double min = 0,
                  const char* autoWord = nullptr, bool above = false)
{
    const auto [n, v] = splitOption(text);
    if (!isOption(n, name)) return false;
    if (v.empty()) return asking = name, true;
    if (autoWord && isOption(v, autoWord)) return value = 0, true;
    const auto d = parseNumber(v);
    if (!d || *d < min || (above && *d <= min)) return why = std::string(name) + " must be a number" + (above ? " above " : " not below ") + num(min) + ".", true;
    value = *d;
    return true;
}

// ---------------------------------------------------------------- Pave

PaveSettings& paveSettings()
{
    static PaveSettings s;
    return s;
}

class PaveCommand : public Command {
public:
    const char* name() const override { return "Pave"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        // A surface of one face selected: that face.
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Brep::Cast(o->geometry.get()) && ON_Brep::Cast(o->geometry.get())->m_F.Count() == 1) {
                m_object = id, m_face = 0;
                ctx.doc.clearSelection();
                break;
            }
        return cont(prompt(), withWarning(ctx.doc, m_why));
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
        if (!m_object) {
            if (in.kind == Input::Kind::Face && in.object) {
                m_object = in.object, m_face = in.part;
                return cont(prompt());
            }
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt(), "Pick the face to pave.");
        }
        if (in.kind == Input::Kind::Curve && in.object) {
            const Object* o = ctx.doc.find(in.object);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || !c->IsClosed()) return cont(prompt(), "The boundary must be a closed curve.");
            m_boundary = in.object;
            return make(ctx);
        }
        if (in.kind == Input::Kind::Enter) return make(ctx);
        return cont(prompt());
    }

private:
    // The settings this run works on (kept for the next run when it finishes).
    PaveSettings m_s = paveSettings();
    std::string m_asking, m_why;
    ObjectId m_object = 0, m_boundary = 0;
    int m_face = -1;

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = m_asking == "Flip" ? "Flip (Yes or No)" : m_asking + " (mm)", p;
        if (!m_object) {
            p.text = "Pick the face to pave";
            p.pickFaces = true;
        } else {
            p.text = "Pick a closed curve over the face to pave inside, or press Enter to pave the whole face";
            p.pickCurve = true;
        }
        const PaveSettings& s = m_s;
        p.options = {{"MinSize", num(s.minSize)}, {"MaxSize", num(s.maxSize)}, {"Gap", num(s.gap)},     {"Margin", num(s.margin)},
                     {"Step", s.step > 0 ? num(s.step) : std::string("None")}, {"Depth", num(s.depth)}, {"Flip", s.flip ? "Yes" : "No"}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        PaveSettings& s = m_s;
        const auto [n, v] = splitOption(text);
        if (isOption(n, "Flip")) {
            s.flip = v.empty() ? !s.flip : isOption(v, "Yes");
            return true;
        }
        double depth = s.depth;
        if (numberOption(text, "Depth", depth, m_asking, m_why, -1e9)) return s.depth = depth, true;
        return numberOption(text, "MinSize", s.minSize, m_asking, m_why, 0, nullptr, true) ||
               numberOption(text, "MaxSize", s.maxSize, m_asking, m_why, 0, nullptr, true) ||
               numberOption(text, "Gap", s.gap, m_asking, m_why) || numberOption(text, "Margin", s.margin, m_asking, m_why) ||
               numberOption(text, "Step", s.step, m_asking, m_why, 0, "None");
    }
    Step make(CommandContext& ctx)
    {
        paveSettings() = m_s;
        PaveSettings s = m_s;
        if (s.maxSize < s.minSize) std::swap(s.maxSize, s.minSize);
        const Object* o = ctx.doc.find(m_object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || m_face < 0 || m_face >= b->m_F.Count()) return cancelled("The face is gone.");
        const ON_Curve* boundary = nullptr;
        if (const Object* bo = ctx.doc.find(m_boundary)) boundary = ON_Curve::Cast(bo->geometry.get());
        const double k = mmToDoc(ctx.doc);
        std::string why;
        const auto gems = paveFace(b->m_F[m_face], boundary, s, k, &why);
        if (gems.empty()) return cont(prompt(), why);
        std::vector<ObjectId> ids;
        double ct = 0;
        for (const PaveGem& g : gems) {
            GemSpec spec = standardGem(GemCut::Round, g.size);
            const ON_Plane f = gemFrameAt(g.at, g.normal, ctx.cplane.xaxis, s.depth * k);
            auto gb = gemBrep(spec, f, k);
            if (!gb) continue;
            if (const ObjectId id = ctx.doc.add(*gb, -1, &f)) ids.push_back(id), ct += gemCarats(spec);
        }
        ctx.doc.setSelection(ids);
        double lo = 1e9, hi = 0;
        for (const auto& g : gems) lo = std::min(lo, g.size), hi = std::max(hi, g.size);
        return done(std::to_string(ids.size()) + " gems paved (" + num(lo) + (hi > lo + 1e-9 ? " to " + num(hi) : std::string()) +
                    " mm, " + num(ct, 3) + " ct). Prongs Shared=Yes puts prongs between them.");
    }
};

// ---------------------------------------------------------------- Prongs

ProngSettings& prongSettings()
{
    static ProngSettings s;
    return s;
}

std::vector<std::unique_ptr<ON_Geometry>> prongsAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double,
                                                      std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto info = parents.empty() || !parents[0] ? std::nullopt : gemOf(*parents[0]);
    if (!info) {
        why = "the gem is gone";
        return out;
    }
    ProngSettings s;
    s.count = int(h.value("count", 4)), s.height = h.value("height", 0), s.diameter = h.value("diameter", 0.7);
    s.below = h.value("below", 0), s.shape = ProngShape(int(h.value("shape", 0))), s.angle = h.value("angle", 0);
    for (const Prong& p : prongLayout({*info}, s))
        if (auto b = prongSolid(p, s, info->scale)) out.push_back(std::move(b));
    if (int(out.size()) != s.count) why = "a prong cannot be made";
    return out;
}

class ProngsCommand : public Command {
public:
    const char* name() const override { return "Prongs"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        return cont(prompt(), withWarning(ctx.doc, m_why));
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
            const auto gems = selectedGems(ctx.doc);
            if (gems.empty()) return cancelled("No gem selected.");
            return make(ctx, gems);
        }
        return cont(prompt());
    }

private:
    // The settings this run works on (kept for the next run when it finishes).
    ProngSettings m_s = prongSettings();
    std::string m_asking, m_why;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Count"   ? "How many prongs on each gem"
                     : m_asking == "Shape" ? "Prong shape (Round, Claw or V)"
                     : m_asking == "Angle" ? "Turn the prongs by (degrees)"
                     : m_asking == "Height" ? "Height above the girdle (mm; Auto: 60% of the crown)"
                                            : m_asking + " (mm)";
            return p;
        }
        const ProngSettings& s = m_s;
        p.text = "Select gems to hold with prongs. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPolysurfaces;
        p.options = {{"Count", std::to_string(s.count)},
                     {"Height", s.height > 0 ? num(s.height) : std::string("Auto")},
                     {"Diameter", num(s.diameter)},
                     {"Below", num(s.below)},
                     {"Shape", prongShapeName(s.shape)},
                     {"Shared", s.shared ? "Yes" : "No"},
                     {"Angle", num(s.angle)}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        ProngSettings& s = m_s;
        const auto [n, v] = splitOption(text);
        if (isOption(n, "Shape")) {
            if (v.empty()) return m_asking = "Shape", true;
            const auto sh = prongShapeNamed(v);
            if (!sh) return m_why = "Shapes: Round, Claw, V.", true;
            s.shape = *sh;
            return true;
        }
        if (isOption(n, "Shared")) {
            s.shared = v.empty() ? !s.shared : isOption(v, "Yes");
            return true;
        }
        if (isOption(n, "Count")) {
            if (v.empty()) return m_asking = "Count", true;
            const auto d = parseNumber(v);
            if (!d || *d < 1 || *d > 24) return m_why = "Count: 1 to 24 prongs.", true;
            s.count = int(std::lround(*d));
            return true;
        }
        if (isOption(n, "Diameter")) return numberOption(text, "Diameter", s.diameter, m_asking, m_why, 0, nullptr, true);
        if (isOption(n, "Below")) return numberOption(text, "Below", s.below, m_asking, m_why);
        if (isOption(n, "Angle")) return numberOption(text, "Angle", s.angle, m_asking, m_why, -360);
        if (isOption(n, "Height")) return numberOption(text, "Height", s.height, m_asking, m_why, 0, "Auto");
        return false;
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        prongSettings() = m_s;
        const ProngSettings& s = m_s;
        std::vector<GemInfo> gems;
        for (ObjectId id : ids) gems.push_back(*gemOf(*ctx.doc.find(id)->geometry));
        const auto layout = prongLayout(gems, s);
        std::vector<ObjectId> made;
        std::vector<std::vector<ObjectId>> perGem(ids.size());
        for (const Prong& p : layout) {
            auto b = prongSolid(p, s, gems[size_t(p.gems.front())].scale);
            if (!b) continue;
            const ObjectId id = ctx.doc.add(*b);
            if (!id) continue;
            made.push_back(id);
            if (p.gems.size() == 1) perGem[size_t(p.gems.front())].push_back(id);
        }
        if (made.empty()) return cancelled("No prong could be made.");
        // History: each gem's own prongs follow it (shared prongs belong to several gems and do not).
        int recorded = 0;
        if (!s.shared)
            for (size_t i = 0; i < ids.size(); ++i) {
                if (perGem[i].empty()) continue;
                HistoryRecord h;
                h.command = "Prongs";
                h.values = {{"count", double(s.count)}, {"height", s.height}, {"diameter", s.diameter}, {"below", s.below},
                            {"shape", double(int(s.shape))}, {"angle", s.angle}};
                recorded += recordHistory(ctx.doc, perGem[i], {ids[i]}, h);
            }
        ctx.doc.setSelection(made);
        return done(std::to_string(made.size()) + " " + lower(prongShapeName(s.shape)) + " prong" + (made.size() == 1 ? "" : "s") +
                    " for " + std::to_string(ids.size()) + " gem" + (ids.size() == 1 ? "" : "s") + (s.shared ? ", shared between neighbours" : "") +
                    "." + (recorded ? " History recorded." : ""));
    }
};

// ---------------------------------------------------------------- Bezel

BezelSettings& bezelSettings()
{
    static BezelSettings s;
    return s;
}

std::vector<std::unique_ptr<ON_Geometry>> bezelAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double,
                                                     std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto info = parents.empty() || !parents[0] ? std::nullopt : gemOf(*parents[0]);
    if (!info) {
        why = "the gem is gone";
        return out;
    }
    BezelSettings s;
    s.height = h.value("height", 0), s.thickness = h.value("thickness", 0.5), s.lip = h.value("lip", 0.2);
    if (auto b = bezelSolid(*info, s)) out.push_back(std::move(b));
    else why = "the bezel cannot be made";
    return out;
}

class BezelCommand : public Command {
public:
    const char* name() const override { return "Bezel"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        return cont(prompt(), withWarning(ctx.doc, m_why));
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
            const auto gems = selectedGems(ctx.doc);
            if (gems.empty()) return cancelled("No gem selected.");
            return make(ctx, gems);
        }
        return cont(prompt());
    }

private:
    // The settings this run works on (kept for the next run when it finishes).
    BezelSettings m_s = bezelSettings();
    std::string m_asking, m_why;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Height" ? "Height of the wall (mm; Auto: down to halfway down the pavilion)" : m_asking + " (mm)";
            return p;
        }
        const BezelSettings& s = m_s;
        p.text = "Select gems to set in bezels. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPolysurfaces;
        p.options = {{"Height", s.height > 0 ? num(s.height) : std::string("Auto")}, {"Thickness", num(s.thickness)}, {"Lip", num(s.lip)}};
        return p;
    }
    bool option(const std::string& text)
    {
        m_why.clear();
        BezelSettings& s = m_s;
        return numberOption(text, "Height", s.height, m_asking, m_why, 0, "Auto") ||
               numberOption(text, "Thickness", s.thickness, m_asking, m_why, 0, nullptr, true) ||
               numberOption(text, "Lip", s.lip, m_asking, m_why);
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        bezelSettings() = m_s;
        const BezelSettings& s = m_s;
        std::vector<ObjectId> made;
        int recorded = 0;
        for (ObjectId g : ids) {
            const auto info = gemOf(*ctx.doc.find(g)->geometry);
            auto b = info ? bezelSolid(*info, s) : nullptr;
            if (!b) continue;
            const ObjectId id = ctx.doc.add(*b);
            if (!id) continue;
            made.push_back(id);
            HistoryRecord h;
            h.command = "Bezel";
            h.values = {{"height", s.height}, {"thickness", s.thickness}, {"lip", s.lip}};
            recorded += recordHistory(ctx.doc, {id}, {g}, h);
        }
        if (made.empty()) return cancelled("No bezel could be made (is the wall higher than the girdle?).");
        ctx.doc.setSelection(made);
        return done(std::to_string(made.size()) + " bezel" + (made.size() == 1 ? "" : "s") + " (wall " + num(s.thickness) + " mm, lip " +
                    num(s.lip) + " mm)." + (recorded ? " History recorded." : ""));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Pave", dn::PaveCommand())
DN_COMMAND("Prongs", dn::ProngsCommand())
DN_COMMAND("Bezel", dn::BezelCommand())
DN_HISTORY("Prongs", dn::prongsAgain)
DN_HISTORY("Bezel", dn::bezelAgain)

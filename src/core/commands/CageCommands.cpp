// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cage, CageEdit, ReleaseFromCage, SelCaptives, ExtractOriginalCaptives (docs/commands/cage_edit.md).
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

#include "core/Cage.h"
#include "core/Command.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name, size_t least = 1)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return typed.size() >= least && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

// Remembered between runs.
CageOptions& remembered()
{
    static CageOptions o;
    return o;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const char* const kCountNames[3] = {"XPointCount", "YPointCount", "ZPointCount"};
const char* const kDegreeNames[3] = {"XDegree", "YDegree", "ZDegree"};

// The selected objects that pass `keep`.
template <class F>
std::vector<ObjectId> selectedWhere(const Document& doc, F keep)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && keep(*o)) out.push_back(id);
    return out;
}

// The cage's options typed (Cage, and CageEdit when it makes a cage): BoundingBox, the point counts and degrees.
// Nothing when `text` is none of them; otherwise a message ("" when fine). `asking` is the count or degree being typed.
std::optional<std::string> cageOptionTyped(CageOptions& o, std::string& asking, const std::string& text)
{
    if (!asking.empty()) {
        char* end = nullptr;
        const long v = std::strtol(text.c_str(), &end, 10);
        if (!end || *end || text.empty()) return std::string("Type a whole number.");
        for (int d = 0; d < 3; ++d) {
            if (asking == kCountNames[d]) {
                if (v < 2 || v > 64) return std::string("The point count goes from 2 to 64.");
                o.points[d] = int(v);
                o.degree[d] = std::min(o.degree[d], o.points[d] - 1);
            }
            if (asking == kDegreeNames[d]) {
                if (v < 1 || v > 11) return std::string("The degree goes from 1 to 11.");
                o.degree[d] = int(v);
                o.points[d] = std::max(o.points[d], o.degree[d] + 1);
            }
        }
        asking.clear();
        return std::string();
    }
    if (isOption(text, "BoundingBox")) {
        o.cplane = !o.cplane;
        return std::string();
    }
    for (int d = 0; d < 3; ++d) {
        if (isOption(text, kCountNames[d], 2)) return asking = kCountNames[d], std::string();
        if (isOption(text, kDegreeNames[d], 2)) return asking = kDegreeNames[d], std::string();
    }
    return std::nullopt;
}

// The prompt while a count or degree is typed.
Prompt cageAskingPrompt(const CageOptions& o, const std::string& asking)
{
    int v = 0;
    for (int d = 0; d < 3; ++d) {
        if (asking == kCountNames[d]) v = o.points[d];
        if (asking == kDegreeNames[d]) v = o.degree[d];
    }
    Prompt p;
    p.text = asking + " <" + std::to_string(v) + ">";
    return p;
}

void addCageOptions(Prompt& p, const CageOptions& o)
{
    p.options.push_back({"BoundingBox", o.cplane ? "CPlane" : "World"});
    for (int d = 0; d < 3; ++d) p.options.push_back({kCountNames[d], std::to_string(o.points[d])});
    for (int d = 0; d < 3; ++d) p.options.push_back({kDegreeNames[d], std::to_string(o.degree[d])});
}

class CageCommand : public Command {
public:
    const char* name() const override { return "Cage"; }
    Step start(CommandContext&, const std::string&) override
    {
        m_asking.clear();
        m_o = remembered();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        CageOptions& o = m_o;
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Preserve") && m_asking.empty()) o.preserve = !o.preserve;
            else if (auto msg = cageOptionTyped(o, m_asking, in.text)) return cont(prompt(), *msg);
            else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects to put in a cage, then press Enter.");
        if (!m_asking.empty()) {  // Enter keeps the value
            m_asking.clear();
            return cont(prompt());
        }
        const std::vector<ObjectId> ids = selectedWhere(ctx.doc, [](const Object& ob) { return ob.geometry && isCatchable(*ob.geometry); });
        if (ids.empty()) return cancelled("No objects to put in a cage: curves, surfaces, polysurfaces, meshes, SubDs and points can be.");
        remembered() = o;
        const ON_Plane frame = o.cplane ? ctx.cplane : ON_xy_plane;
        auto cage = makeCage(boxIn(ctx.doc, ids, frame), frame, o);
        if (!cage) return cancelled("The cage could not be made.");
        const ObjectId cid = ctx.doc.add(*cage);
        if (!cid) return cancelled("The cage could not be made.");
        std::string why;
        const int n = catchOnControl(ctx.doc, cid, ids, o.preserve, &why);
        ctx.doc.clearSelection();
        ctx.doc.allPointsOff();
        ctx.doc.setPointsOn(cid, true);  // its points show, ready to drag
        std::string msg = "Cage made round " + plural(size_t(n), "object", "objects") + ".";
        if (!why.empty()) msg += " " + why;
        return done(msg);
    }

private:
    Prompt prompt() const
    {
        const CageOptions& o = m_o;
        if (!m_asking.empty()) return cageAskingPrompt(o, m_asking);
        Prompt p;
        p.text = "Select captive objects. Press Enter when done";
        p.selectObjects = true;
        addCageOptions(p, o);
        p.options.push_back({"Preserve", o.preserve ? "Yes" : "No"});
        return p;
    }
    std::string m_asking;
    CageOptions m_o;
};

class CageEditCommand : public Command {
public:
    const char* name() const override { return "CageEdit"; }
    Step start(CommandContext&, const std::string&) override
    {
        m_captives.clear();
        m_o = remembered();
        m_asking.clear();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (m_asking.empty() && isOption(in.text, "Preserve")) {
                m_o.preserve = !m_o.preserve;
                return cont(prompt());
            }
            // At the control step, the options of the cage Enter makes (the user, 2026-11-14).
            if (!m_captives.empty())
                if (auto msg = cageOptionTyped(m_o, m_asking, in.text)) return cont(prompt(), *msg);
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (!m_asking.empty()) {  // Enter keeps the value
            m_asking.clear();
            return cont(prompt());
        }
        if (m_captives.empty()) {
            m_captives = selectedWhere(ctx.doc, [](const Object& o) { return !isControlObject(o); });
            if (m_captives.empty()) return cancelled("No objects to put under control.");
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        const std::vector<ObjectId> controls = selectedWhere(ctx.doc, [](const Object& o) {
            return o.geometry && (isCage(*o.geometry) || ON_Curve::Cast(o.geometry.get()));
        });
        std::vector<ObjectId> captives;
        for (ObjectId id : m_captives)
            if (controls.empty() || id != controls.front()) captives.push_back(id);
        if (controls.empty()) {
            const bool surface = !selectedWhere(ctx.doc, [](const Object& o) { return ON_Brep::Cast(o.geometry.get()) != nullptr; }).empty();
            if (surface) return cancelled("A surface cannot be a control object yet: use a cage or a curve.");
            // Nothing picked (the user, 2026-11-14): a cage round the captives, as Cage makes it.
            const CageOptions o = m_o;
            remembered() = o;
            std::vector<ObjectId> catchable;
            for (ObjectId id : m_captives)
                if (const Object* ob = ctx.doc.find(id); ob && ob->geometry && isCatchable(*ob->geometry)) catchable.push_back(id);
            if (catchable.empty()) return cancelled("No objects to put in a cage: curves, surfaces, polysurfaces, meshes, SubDs and points can be.");
            const ON_Plane frame = o.cplane ? ctx.cplane : ON_xy_plane;
            auto cage = makeCage(boxIn(ctx.doc, catchable, frame), frame, o);
            const ObjectId cid = cage ? ctx.doc.add(*cage) : ObjectId(0);
            if (!cid) return cancelled("The cage could not be made.");
            std::string why;
            const int n = catchOnControl(ctx.doc, cid, catchable, o.preserve, &why);
            ctx.doc.clearSelection();
            ctx.doc.allPointsOff();
            ctx.doc.setPointsOn(cid, true);
            std::string msg = "Cage made round " + plural(size_t(n), "object", "objects") + ".";
            if (!why.empty()) msg += " " + why;
            return done(msg);
        }
        std::string why;
        remembered().preserve = m_o.preserve;
        const int n = catchOnControl(ctx.doc, controls.front(), captives, m_o.preserve, &why);
        ctx.doc.clearSelection();
        if (!n) return cancelled(why.empty() ? "Nothing was put under control." : why);
        ctx.doc.setPointsOn(controls.front(), true);
        std::string msg = plural(size_t(n), "object", "objects") + " put under control.";
        if (!why.empty()) msg += " " + why;
        return done(msg);
    }

private:
    Prompt prompt() const
    {
        if (!m_asking.empty()) return cageAskingPrompt(m_o, m_asking);
        Prompt p;
        p.selectObjects = true;
        if (m_captives.empty()) {
            p.text = "Select captive objects. Press Enter when done";
            p.options = {{"Preserve", m_o.preserve ? "Yes" : "No"}};
        } else {
            p.text = "Select the control object (a cage or a curve), or press Enter for a cage round them";
            addCageOptions(p, m_o);
        }
        return p;
    }
    std::vector<ObjectId> m_captives;
    CageOptions m_o;        // Preserve, and the cage Enter makes at the control step
    std::string m_asking;   // a point count or degree being typed
};

// Select objects, press Enter, act on them.
class OnSelectedCommand : public Command {
public:
    enum class Kind { Release, SelCaptives, Extract };
    explicit OnSelectedCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Release: return "ReleaseFromCage";
        case Kind::SelCaptives: return "SelCaptives";
        case Kind::Extract: return "ExtractOriginalCaptives";
        }
        return "";
    }
    bool recordsUndo() const override { return m_kind != Kind::SelCaptives; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return act(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (ctx.doc.selected().empty()) return cancelled();
        return act(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.text = m_kind == Kind::SelCaptives ? "Select control objects. Press Enter when done"
                 : m_kind == Kind::Release   ? "Select captive objects to release. Press Enter when done"
                                             : "Select captive objects. Press Enter when done";
        return p;
    }
    Step act(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        if (m_kind == Kind::SelCaptives) {
            const std::vector<ObjectId> controls = selectedWhere(d, [](const Object& o) { return isControlObject(o); });
            const std::vector<ObjectId> caps = captivesOf(d, controls);
            d.clearSelection();
            if (caps.empty()) return done("No captives.");
            d.selectBatch(caps);
            return done(plural(caps.size(), "captive", "captives") + " selected.");
        }
        const std::vector<ObjectId> caps = selectedWhere(d, [&](const Object& o) { return isCaptive(d, o); });
        d.clearSelection();
        if (caps.empty()) return cancelled("No captive objects selected.");
        if (m_kind == Kind::Release) {
            const int n = release(d, caps);
            return done(plural(size_t(n), "object", "objects") + " released.");
        }
        const std::vector<ObjectId> made = extractOriginals(d, caps);
        if (!made.empty()) d.selectBatch(made);
        return done(plural(made.size(), "original", "originals") + " extracted.");
    }
    Kind m_kind;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Cage", dn::CageCommand())
DN_COMMAND("CageEdit", dn::CageEditCommand())
DN_COMMAND("ReleaseFromCage", dn::OnSelectedCommand(dn::OnSelectedCommand::Kind::Release))
DN_COMMAND("SelCaptives", dn::OnSelectedCommand(dn::OnSelectedCommand::Kind::SelCaptives))
DN_COMMAND("ExtractOriginalCaptives", dn::OnSelectedCommand(dn::OnSelectedCommand::Kind::Extract))

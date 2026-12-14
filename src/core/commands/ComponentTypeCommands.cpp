// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50A (docs/commands/components.md): the ComponentType command. Component types are the library's
// (data/arch_components) or the document's own; this lists and describes them, edits one in the document (every door
// and window using it is made again, in the same undo step, and the answer says how many), duplicates one under a new
// id, and drops the document's own copy again.
//   ComponentType List [Kind=window]                     the types (library and this document's)
//   ComponentType Describe=arch-window                   one type's parameters, recipe and users
//   ComponentType Edit=arch-window FrameWidth=70 Glass=12   defaults changed in this document (lengths in model units)
//   ComponentType Duplicate=arch-window As=wide-window [Name=Wide_window]   a copy of its own
//   ComponentType Reset=arch-window                      the document's copy dropped (the library's again)
#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentType.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementIntent.h"  // card 50D: placed components made again now, and counted

namespace dn {

namespace {

namespace comp = dn::component;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Words of a typed line; "quoted words" stay one (the quotes taken off).
std::vector<std::string> words(const std::string& text)
{
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any = false;
    for (char c : text) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
            continue;
        }
        if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
            if (any || !cur.empty()) out.push_back(cur);
            cur.clear();
            any = false;
            continue;
        }
        cur += c;
    }
    if (any || !cur.empty()) out.push_back(cur);
    return out;
}

std::string unitName(const Document& doc)
{
    switch (doc.units()) {
    case ON::LengthUnitSystem::Millimeters: return "mm";
    case ON::LengthUnitSystem::Centimeters: return "cm";
    case ON::LengthUnitSystem::Meters: return "m";
    case ON::LengthUnitSystem::Inches: return "in";
    case ON::LengthUnitSystem::Feet: return "ft";
    default: return "units";
    }
}

double perMm(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }

class ComponentTypeCommand : public Command {
public:
    const char* name() const override { return "ComponentType"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_mode.clear(), m_id.clear(), m_as.clear(), m_name.clear(), m_kind.clear();
        m_changes.clear();
        m_done = false;
        std::string said;
        for (const std::string& w : words(args)) {
            const Step s = option(ctx, w, said);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_done) return {Step::State::Done, {}, said};
        if (!m_mode.empty() && !ctx.optionsWaiting) return apply(ctx, said);
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            for (const std::string& w : words(in.text)) {
                const Step s = option(ctx, w, said);
                if (s.state != Step::State::Continue) return s;
            }
            if (m_done) return {Step::State::Done, {}, said};
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_mode.empty()) return {Step::State::Cancelled, {}, {}};
            return apply(ctx, {});
        }
        return cont({});
    }

private:
    std::string m_mode, m_id, m_as, m_name, m_kind;
    std::vector<std::pair<std::string, std::string>> m_changes;
    bool m_done = false;

    Prompt prompt() const
    {
        Prompt p;
        if (m_mode == "edit")
            p.text = tr("Edit %1: type Key=Value (lengths in the model's units), then press Enter", m_id);
        else if (m_mode == "duplicate")
            p.text = tr("Duplicate %1: As=NEW_ID (and Name=), then press Enter", m_id);
        else if (m_mode == "reset")
            p.text = tr("Press Enter to drop this document's copy of %1", m_id);
        else
            p.text = tr("Component types: List, Describe=ID, Edit=ID Key=Value ..., Duplicate=ID As=NEW_ID, Reset=ID");
        p.enterAfterOptions = true;
        p.options = {{"List", ""}, {"Describe", ""}, {"Edit", m_mode == "edit" ? m_id : ""}, {"Duplicate", m_mode == "duplicate" ? m_id : ""},
                     {"As", m_as}, {"Name", m_name}, {"Reset", m_mode == "reset" ? m_id : ""}, {"Kind", m_kind}};
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    std::string listText(const Document& doc) const
    {
        std::string s = "Component types (ComponentType Describe=ID for one; * this document's own, + edited here):";
        std::string kind;
        for (const std::string& id : comp::allIds(&doc)) {
            const comp::TypePtr t = comp::find(&doc, id);
            if (!t || (!m_kind.empty() && lowerOf(t->kind) != lowerOf(m_kind))) continue;
            if (t->kind != kind) s += "\n " + t->kind + ":", kind = t->kind;
            const bool own = comp::inDocument(doc, id);
            const auto users = comp::users(doc, id);
            s += std::string("\n  ") + (own ? (comp::library(id) ? "+ " : "* ") : "  ") + t->id + "  " + t->name + " / " + t->nameZh;
            if (!users.empty()) s += "  (" + std::to_string(users.size()) + " in use)";
        }
        return s;
    }

    Step option(CommandContext& ctx, const std::string& text, std::string& said)
    {
        const size_t eq = text.find('=');
        const std::string key = lowerOf(eq == std::string::npos ? text : text.substr(0, eq)), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        auto say = [&](const std::string& s) { said += (said.empty() ? "" : "\n") + s; };
        if (key == "kind") {
            const auto ks = comp::kinds();
            if (!value.empty() && std::find(ks.begin(), ks.end(), lowerOf(value)) == ks.end()) {
                std::string list;
                for (const auto& k : ks) list += (list.empty() ? "" : ", ") + k;
                say("ComponentType: Kind is one of " + list + ".");
                return cont(said);
            }
            m_kind = lowerOf(value);
            if (m_done) said = listText(ctx.doc);
            return cont(said);
        }
        if (key == "list") {
            say(listText(ctx.doc));
            m_done = true;
            return cont(said);
        }
        if (key == "describe") {
            std::string why;
            const comp::TypePtr t = comp::find(&ctx.doc, value, &why);
            if (!t) {
                say("ComponentType: " + (value.empty() ? std::string("Describe=ID (ComponentType List shows the ids)") : why) + ".");
                return cont(said);
            }
            say(comp::describe(*t, &ctx.doc, perMm(ctx.doc), unitName(ctx.doc)));
            m_done = true;
            return cont(said);
        }
        if (key == "edit" || key == "duplicate" || key == "reset") {
            std::string why;
            if (!comp::find(&ctx.doc, value, &why)) {
                say("ComponentType: " + (value.empty() ? key + "=ID (ComponentType List shows the ids)" : why) + ".");
                return cont(said);
            }
            m_mode = key, m_id = value;
            return cont(said);
        }
        if (key == "as") {
            m_as = lowerOf(value);
            return cont(said);
        }
        if (key == "name" && m_mode == "duplicate") {
            m_name = value;
            std::replace(m_name.begin(), m_name.end(), '_', ' ');
            return cont(said);
        }
        if (m_mode == "edit" && eq != std::string::npos) {
            std::string v = value;
            if (key == "name" || key == "namezh" || key == "name_zh" || key == "describe" || key == "describezh" || key == "describe_zh") std::replace(v.begin(), v.end(), '_', ' ');
            m_changes.push_back({text.substr(0, eq), v});
            return cont(said);
        }
        say("ComponentType: unknown input \"" + text + "\" (List, Kind=, Describe=ID, Edit=ID Key=Value ..., Duplicate=ID As=NEW Name=, Reset=ID).");
        return cont(said);
    }

    Step apply(CommandContext& ctx, std::string said)
    {
        Document& doc = ctx.doc;
        std::string why;
        std::vector<std::string> what;
        const std::vector<ObjectId> users = place::say::usersOf(doc, m_id);  // card 50D: placed ones too
        if (m_mode == "duplicate") {
            if (m_as.empty()) return cont(said + "ComponentType: give the copy's id: As=NEW (lower case words with -).");
            if (!comp::duplicate(doc, m_id, m_as, m_name, "ComponentType", &why)) return cont(said + "ComponentType: " + why + ".");
            const comp::TypePtr t = comp::find(&doc, m_as);
            return {Step::State::Done, {}, said + "ComponentType: " + m_id + " duplicated as " + m_as + " (\"" + (t ? t->name : m_as) +
                                               "\"), kept in this document. ComponentType Edit=" + m_as + " changes it; ArchSet Type=" + m_as +
                                               " gives it to selected doors or windows."};
        }
        if (m_mode == "edit") {
            if (m_changes.empty()) return cont(said + "ComponentType: type what to change: Key=Value (ComponentType Describe=" + m_id + " lists the keys).");
            if (!comp::edit(doc, m_id, m_changes, perMm(doc), "ComponentType", &why, &what)) return cont(said + "ComponentType: " + why + ".");
        } else if (m_mode == "reset") {
            if (!comp::reset(doc, m_id, "ComponentType", &why)) return cont(said + "ComponentType: " + why + ".");
        }
        // Every door and window using it made again (35A's update; the walls they are in follow too).
        const arch::Report r = arch::update(doc);
        std::set<ObjectId> rebuilt(r.rebuilt.begin(), r.rebuilt.end());
        // Card 50D: the placed components using it (on solids, Sketch walls, masses) are made again here too, not only at
        // the step's end, so the answer counts them (it said "0 made again" for them before).
        const place::Report pr = place::update(doc);
        rebuilt.insert(pr.rebuilt.begin(), pr.rebuilt.end());
        int n = 0, doors = 0, windows = 0;
        for (ObjectId id : users)
            if (rebuilt.count(id)) {
                ++n;
                const Object* o = doc.find(id);
                bool door = o && arch::kindOf(*o) == arch::Kind::Door;
                if (o && place::isPlaced(*o))
                    if (const Info d = place::details(doc, *o); d.get("type_kind")) door = d.get("type_kind")->text == "door";
                (door ? doors : windows) += 1;
            }
        std::string msg = said + "ComponentType: " + m_id + (m_mode == "edit" ? " edited in this document" : " is the library's again");
        if (!what.empty()) {
            msg += " (";
            for (size_t i = 0; i < what.size(); ++i) msg += (i ? "; " : "") + what[i];
            msg += ")";
        }
        msg += ". " + std::to_string(n) + (n == 1 ? " object" : " objects") + " using it made again";
        if (n) msg += " (" + std::to_string(doors) + (doors == 1 ? " door, " : " doors, ") + std::to_string(windows) + (windows == 1 ? " window)" : " windows)");
        msg += users.size() > size_t(n) ? "; " + std::to_string(users.size() - size_t(n)) + " use it unchanged." : ".";
        if (const std::string s = r.summary(); !s.empty()) msg += " " + s;
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ComponentType", dn::ComponentTypeCommand())

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GroupCommands.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Prompt ask(std::string text) { return {std::move(text), {}}; }

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string plural(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Every member of `group` without it (and, with `andInner`, without the groups inside it on those members).
void removeGroup(Document& doc, int group)
{
    for (ObjectId m : doc.groupMembers(group)) {
        auto gs = doc.find(m)->groups;
        gs.erase(std::remove_if(gs.begin(), gs.end(), [group](const GroupRef& g) { return g.id == group; }), gs.end());
        doc.setGroups(m, gs);
    }
}

}  // namespace

// ---- shared: selecting objects

Prompt GroupCommandBase::selectPrompt() const
{
    Prompt p = ask(selectText());
    p.selectObjects = true;
    return p;
}

Step GroupCommandBase::start(CommandContext& ctx, const std::string&)
{
    m_objects = ctx.doc.selected();
    if (!m_objects.empty()) {
        m_selecting = false;
        return withObjects(ctx);
    }
    return cont(selectPrompt());
}

Step GroupCommandBase::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_selecting) return more(ctx, in);
    if (in.kind != Input::Kind::Enter) return cont(selectPrompt(), "Select objects in a viewport, then press Enter.");
    m_objects = ctx.doc.selected();
    if (m_objects.empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
    m_selecting = false;
    return withObjects(ctx);
}

Step GroupCommandBase::more(CommandContext&, const Input&) { return {Step::State::Cancelled, {}, {}}; }

// ---- Group

Step GroupCommand::withObjects(CommandContext& ctx)
{
    if (m_objects.size() < 2) return {Step::State::Cancelled, {}, "A group needs at least two objects."};
    m_default = ctx.doc.newGroupName();
    return cont(ask("Group name <" + m_default + ">"));
}

Step GroupCommand::more(CommandContext& ctx, const Input& in)
{
    std::string name = m_default;
    if (in.kind == Input::Kind::Text && !in.text.empty()) name = in.text;
    else if (in.kind != Input::Kind::Enter) return cont(ask("Group name <" + m_default + ">"), "Type a name, or press Enter.");
    for (const GroupRef& g : ctx.doc.groups())
        if (g.name == name) return cont(ask("Group name <" + m_default + ">"), "A group is already called \"" + name + "\".");
    // The new group goes round everything selected: inside it, the groups they were already in.
    const GroupRef g{ctx.doc.newGroupId(), name};
    for (ObjectId id : m_objects) {
        auto gs = ctx.doc.find(id)->groups;
        gs.push_back(g);
        ctx.doc.setGroups(id, gs);
    }
    return done(plural(m_objects.size(), "object", "objects") + " grouped as \"" + name + "\".");
}

// ---- Ungroup, UngroupAll

Step UngroupCommand::withObjects(CommandContext& ctx)
{
    std::set<int> groups;
    for (ObjectId id : m_objects) {
        const auto& gs = ctx.doc.find(id)->groups;
        if (gs.empty()) continue;
        if (m_all) for (const GroupRef& g : gs) groups.insert(g.id);
        else groups.insert(gs.back().id);  // one level: the outermost
    }
    if (groups.empty()) return {Step::State::Cancelled, {}, "No groups selected."};
    for (int g : groups) removeGroup(ctx.doc, g);
    return done(plural(groups.size(), "group", "groups") + " ungrouped.");
}

// ---- AddToGroup

Step AddToGroupCommand::withObjects(CommandContext& ctx)
{
    ctx.doc.clearSelection();
    Prompt p = ask("Select an object in the group to add to. Press Enter when done");
    p.selectObjects = true;
    return cont(p);
}

Step AddToGroupCommand::more(CommandContext& ctx, const Input& in)
{
    Prompt p = ask("Select an object in the group to add to. Press Enter when done");
    p.selectObjects = true;
    if (in.kind != Input::Kind::Enter) return cont(p, "Select a grouped object, then press Enter.");
    const GroupRef* target = nullptr;
    for (ObjectId id : ctx.doc.selected())
        if (std::find(m_objects.begin(), m_objects.end(), id) == m_objects.end())
            if (const Object* o = ctx.doc.find(id); o && !o->groups.empty()) {
                target = &o->groups.back();
                break;
            }
    if (!target) return cont(p, "That object is not in a group.");
    const GroupRef g = *target;
    std::size_t n = 0;
    for (ObjectId id : m_objects) {
        auto gs = ctx.doc.find(id)->groups;
        if (std::any_of(gs.begin(), gs.end(), [&](const GroupRef& r) { return r.id == g.id; })) continue;
        gs.push_back(g);
        ctx.doc.setGroups(id, gs);
        ++n;
    }
    ctx.doc.setSelection(ctx.doc.groupMembers(g.id));
    return done(plural(n, "object", "objects") + " added to \"" + g.name + "\".");
}

// ---- RemoveFromGroup

Step RemoveFromGroupCommand::withObjects(CommandContext& ctx)
{
    std::size_t n = 0;
    for (ObjectId id : m_objects)
        if (!ctx.doc.find(id)->groups.empty()) {
            ctx.doc.setGroups(id, {});
            ++n;
        }
    if (!n) return {Step::State::Cancelled, {}, "None of them is in a group."};
    return done(plural(n, "object", "objects") + " taken out of their groups.");
}

// ---- SetGroupName

Step SetGroupNameCommand::withObjects(CommandContext& ctx)
{
    for (ObjectId id : m_objects)
        if (const auto& gs = ctx.doc.find(id)->groups; !gs.empty()) {
            m_group = gs.back().id;
            m_current = gs.back().name;
            return cont(ask("New group name <" + m_current + ">"));
        }
    return {Step::State::Cancelled, {}, "No group selected."};
}

Step SetGroupNameCommand::more(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Enter) return done();
    if (in.kind != Input::Kind::Text || in.text.empty()) return cont(ask("New group name <" + m_current + ">"));
    const std::string name = in.text;
    for (const GroupRef& g : ctx.doc.groups())
        if (g.name == name && g.id != m_group)
            return cont(ask("New group name <" + m_current + ">"), "A group is already called \"" + name + "\".");
    for (ObjectId m : ctx.doc.groupMembers(m_group)) {
        auto gs = ctx.doc.find(m)->groups;
        for (GroupRef& g : gs)
            if (g.id == m_group) g.name = name;
        ctx.doc.setGroups(m, gs);
    }
    return done("Group renamed \"" + name + "\".");
}

// ---- SelGroup

Step SelGroupCommand::start(CommandContext& ctx, const std::string&)
{
    const auto groups = ctx.doc.groups();
    if (groups.empty()) return {Step::State::Cancelled, {}, "There are no groups."};
    std::string list = "Groups:";
    for (const GroupRef& g : groups) list += " " + g.name;
    return cont(ask("Name of group to select"), list);
}

Step SelGroupCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
    // The name as typed, else regardless of case, as SelName and SelLayer (修正 2026-11-19, batch 29A).
    const auto groups = ctx.doc.groups();
    const GroupRef* found = nullptr;
    for (const GroupRef& g : groups)
        if (!found && g.name == in.text) found = &g;
    for (const GroupRef& g : groups)
        if (!found && lowered(g.name) == lowered(in.text)) found = &g;
    if (!found) return cont(ask("Name of group to select"), "No group is called \"" + in.text + "\".");
    std::vector<ObjectId> pick;
    for (ObjectId m : ctx.doc.groupMembers(found->id))
        if (ctx.doc.isSelectable(*ctx.doc.find(m))) pick.push_back(m);
    ctx.doc.setSelection(pick);
    return done(plural(pick.size(), "object", "objects") + " selected.");
}

}  // namespace dn

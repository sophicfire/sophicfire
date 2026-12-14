// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Block commands (docs/commands/blocks.md): Block, BlockEdit and BlockEditClose, AddObjectsToBlock, BlockManager (on the
// command line; the window shows its panel instead), BlockInstances, BlockResetScale, SelBlockInstance,
// SelBlockInstanceNamed, CreateUniqueBlock, MirroredBlockInstances and SelMirroredBlocks.
#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Blocks.h"
#include "core/Command.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// The selected block instances.
std::vector<ObjectId> selectedInstances(const Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && instanceRef(*o)) out.push_back(id);
    return out;
}

Prompt selectPrompt(const std::string& text, unsigned kinds = SelectBlocks)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = kinds;
    return p;
}

// A command working on the selected block instances: the ones selected before it starts, or picked then, Enter.
class InstancesCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto ids = selectedInstances(ctx.doc);
        if (!ids.empty()) return act(ctx, ids, args);
        ctx.doc.clearSelection();
        return cont(selectPrompt(what()));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            const auto ids = selectedInstances(ctx.doc);
            if (ids.empty()) return cancelled("No block instances selected.");
            return act(ctx, ids, {});
        }
        return cont(selectPrompt(what()), "Pick block instances, then press Enter.");
    }

protected:
    virtual std::string what() const = 0;
    virtual Step act(CommandContext& ctx, const std::vector<ObjectId>& ids, const std::string& args) = 0;
};

// ---- Block

class BlockCommand : public Command {
public:
    const char* name() const override { return "Block"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return takeObjects(ctx);
        return cont(selectPrompt("Select objects to make a block of. Press Enter when done", SelectAnyKind));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : takeObjects(ctx);
            return cont(selectPrompt("Select objects to make a block of. Press Enter when done", SelectAnyKind));
        }
        if (!m_base) {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            else if (in.kind == Input::Kind::Enter) return cancelled();
            if (!p) return cont(basePrompt(), "Pick the block's base point, or type it (x,y,z).");
            ctx.lastPoint = p;
            m_base = p;
            return cont(namePrompt(ctx));
        }
        std::string name = in.kind == Input::Kind::Text ? trim(in.text) : std::string();
        if (in.kind == Input::Kind::Enter) name = uniqueBlockName(ctx.doc, "Block 01");
        if (name.empty()) return cont(namePrompt(ctx));
        std::string why;
        const ObjectId inst = makeBlock(ctx.doc, m_ids, *m_base, name, &why);
        if (!inst) return cont(namePrompt(ctx), why);
        ctx.doc.setSelection({inst});
        return done("Block \"" + name + "\" made of " + count(m_ids.size(), "object", "objects") + "; one instance in their place.");
    }

private:
    std::vector<ObjectId> m_ids;
    std::optional<ON_3dPoint> m_base;
    Step takeObjects(CommandContext& ctx)
    {
        m_ids = ctx.doc.selected();
        return cont(basePrompt());
    }
    static Prompt basePrompt()
    {
        Prompt p;
        p.text = "Block base point";
        return p;
    }
    static Prompt namePrompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Block name <" + uniqueBlockName(ctx.doc, "Block 01") + ">";
        return p;
    }
};

// ---- BlockEdit, BlockEditClose

class BlockEditCommand : public Command {
public:
    const char* name() const override { return "BlockEdit"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ctx.doc.blockEdit()) return cancelled("A block is being edited already: finish it with BlockEditClose (or the Done button).");
        const auto ids = selectedInstances(ctx.doc);
        if (ids.size() == 1) return begin(ctx, ids[0]);
        ctx.doc.clearSelection();
        return cont(selectPrompt("Select a block instance to edit"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        const auto ids = selectedInstances(ctx.doc);
        if (!ids.empty()) return begin(ctx, ids.back());
        if (in.kind == Input::Kind::Enter) return cancelled();
        return cont(selectPrompt("Select a block instance to edit"));
    }

private:
    Step begin(CommandContext& ctx, ObjectId id)
    {
        const ON_InstanceRef* ref = instanceRef(*ctx.doc.find(id));
        const BlockDefinition* def = ctx.doc.block(ref->m_instance_definition_uuid);
        const std::string name = def ? def->name : std::string();
        std::string why;
        if (!beginBlockEdit(ctx.doc, id, &why)) return cancelled(why);
        return done("Editing block \"" + name + "\" in place: change it with any command, then BlockEditClose (or Done) to put it back; "
                    "BlockEditClose Discard gives the changes up.");
    }
};

class BlockEditCloseCommand : public Command {
public:
    const char* name() const override { return "BlockEditClose"; }
    bool recordsUndo() const override { return false; }  // the whole edit becomes one step of its own
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.doc.blockEdit()) return cancelled("No block is being edited.");
        std::string a = trim(args);
        std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        const bool keep = a != "discard" && a != "cancel";
        const BlockDefinition* def = ctx.doc.block(ctx.doc.blockEdit()->block);
        const std::string name = def ? def->name : std::string();
        std::string why;
        if (!finishBlockEdit(ctx.doc, keep, &why)) return cancelled(why);
        if (!keep) return done("Block \"" + name + "\" left as it was.");
        return done("Block \"" + name + "\" changed; " + count(blockInstances(ctx.doc, ctx.doc.blockNamed(name) ? ctx.doc.blockNamed(name)->id : ON_nil_uuid).size(), "instance shows", "instances show") +
                    " the change.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---- AddObjectsToBlock

class AddObjectsToBlockCommand : public Command {
public:
    const char* name() const override { return "AddObjectsToBlock"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        return cont(selectPrompt("Select the block instance to add objects to"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_instance) {
            const auto ids = selectedInstances(ctx.doc);
            if (ids.empty()) return in.kind == Input::Kind::Enter ? cancelled() : cont(selectPrompt("Select the block instance to add objects to"));
            m_instance = ids.back();
            ctx.doc.clearSelection();
            return cont(selectPrompt("Select objects to add to the block. Press Enter when done", SelectAnyKind));
        }
        if (in.kind != Input::Kind::Enter) return cont(selectPrompt("Select objects to add to the block. Press Enter when done", SelectAnyKind));
        std::vector<ObjectId> ids = ctx.doc.selected();
        std::erase(ids, m_instance);
        if (ids.empty()) return cancelled();
        std::string why;
        if (!addObjectsToBlock(ctx.doc, m_instance, ids, &why)) return cancelled(why);
        ctx.doc.setSelection({m_instance});
        return done(count(ids.size(), "object", "objects") + " added to the block; every instance shows them.");
    }

private:
    ObjectId m_instance = 0;
};

// ---- BlockManager (command line): the definitions with their instance counts.

class BlockManagerCommand : public Command {
public:
    const char* name() const override { return "BlockManager"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ctx.doc.blocks().empty()) return done("No blocks in this model.");
        std::string out = count(ctx.doc.blocks().size(), "block", "blocks") + ":";
        for (const BlockDefinition& b : ctx.doc.blocks()) {
            out += " \"" + b.name + "\" (" + count(blockInstances(ctx.doc, b.id).size(), "instance", "instances");
            if (const int n = nestedUses(ctx.doc, b.id)) out += ", " + std::to_string(n) + " in other blocks";
            out += ")";
        }
        return done(out);
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---- BlockInstances: every instance of the block picked (or named) selected, and counted.

class BlockInstancesCommand : public Command {
public:
    const char* name() const override { return "BlockInstances"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!trim(args).empty()) return byName(ctx, trim(args));
        const auto ids = selectedInstances(ctx.doc);
        if (!ids.empty()) return of(ctx, instanceRef(*ctx.doc.find(ids.back()))->m_instance_definition_uuid);
        ctx.doc.clearSelection();
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) return byName(ctx, trim(in.text));
        const auto ids = selectedInstances(ctx.doc);
        if (!ids.empty()) return of(ctx, instanceRef(*ctx.doc.find(ids.back()))->m_instance_definition_uuid);
        if (in.kind == Input::Kind::Enter) return cancelled();
        return cont(prompt(ctx));
    }

private:
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p = selectPrompt("Select a block instance, or type a block's name");
        for (const BlockDefinition& b : ctx.doc.blocks()) p.options.push_back({b.name, {}});
        return p;
    }
    Step byName(CommandContext& ctx, const std::string& name)
    {
        const BlockDefinition* b = ctx.doc.blockNamed(name);
        if (!b) return cont(prompt(ctx), "No block named \"" + name + "\".");
        return of(ctx, b->id);
    }
    static Step of(CommandContext& ctx, const ON_UUID& block)
    {
        const BlockDefinition* b = ctx.doc.block(block);
        std::vector<ObjectId> ids;
        for (ObjectId id : blockInstances(ctx.doc, block))
            if (const Object* o = ctx.doc.find(id); o && ctx.doc.isSelectable(*o)) ids.push_back(id);
        const size_t all = blockInstances(ctx.doc, block).size();
        ctx.doc.setSelection(ids);
        std::string msg = "Block \"" + (b ? b->name : std::string()) + "\": " + count(all, "instance", "instances");
        if (ids.size() != all) msg += " (" + std::to_string(ids.size()) + " selected; the others are hidden or locked)";
        if (const int n = nestedUses(ctx.doc, block)) msg += ", and used " + std::to_string(n) + (n == 1 ? " time" : " times") + " in other blocks";
        return done(msg + ".");
    }
};

// ---- BlockResetScale

class BlockResetScaleCommand : public InstancesCommand {
public:
    const char* name() const override { return "BlockResetScale"; }

protected:
    std::string what() const override { return "Select block instances to reset the scale of. Press Enter when done"; }
    Step act(CommandContext& ctx, const std::vector<ObjectId>& ids, const std::string&) override
    {
        size_t changed = 0;
        for (ObjectId id : ids) changed += resetBlockScale(ctx.doc, id);
        if (!changed) return done("The instances were not scaled.");
        return done(count(changed, "instance", "instances") + " back to scale 1 (position and turning kept).");
    }
};

// ---- CreateUniqueBlock

class CreateUniqueBlockCommand : public InstancesCommand {
public:
    const char* name() const override { return "CreateUniqueBlock"; }

protected:
    std::string what() const override { return "Select block instances to give a block of their own. Press Enter when done"; }
    Step act(CommandContext& ctx, const std::vector<ObjectId>& ids, const std::string&) override
    {
        std::string names;
        for (ObjectId id : ids) {
            const std::string n = makeUniqueBlock(ctx.doc, id);
            if (!n.empty()) names += (names.empty() ? "\"" : ", \"") + n + "\"";
        }
        if (names.empty()) return cancelled("Nothing changed.");
        return done("Each instance now has a block of its own: " + names + ".");
    }
};

// ---- SelBlockInstance, SelMirroredBlocks / MirroredBlockInstances

class SelBlocksCommand : public Command {
public:
    explicit SelBlocksCommand(bool mirrored, const char* name) : m_mirrored(mirrored), m_name(name) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Document& d = ctx.doc;
        std::vector<ObjectId> ids = d.selected();
        size_t added = 0;
        for (const Object& o : d.objects()) {
            const ON_InstanceRef* r = instanceRef(o);
            if (!r || !d.isSelectable(o) || d.isSelected(o.id) || (m_mirrored && !isMirrored(r->m_xform))) continue;
            ids.push_back(o.id), ++added;
        }
        if (!added) return done(m_mirrored ? "No mirrored block instances." : "No block instances.");
        d.setSelection(ids);
        return done(count(added, m_mirrored ? "mirrored block instance" : "block instance",
                          m_mirrored ? "mirrored block instances" : "block instances") +
                    " added to the selection.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }

private:
    bool m_mirrored;
    const char* m_name;
};

// ---- SelBlockInstanceNamed: the instances of the block named (an option for each block).

class SelBlockInstanceNamedCommand : public Command {
public:
    const char* name() const override { return "SelBlockInstanceNamed"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (ctx.doc.blocks().empty()) return done("No blocks in this model.");
        if (!trim(args).empty()) return pick(ctx, trim(args));
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) return pick(ctx, trim(in.text));
        return cont(prompt(ctx));
    }

private:
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Name of the block whose instances to select";
        for (const BlockDefinition& b : ctx.doc.blocks()) p.options.push_back({b.name, {}});
        return p;
    }
    static Step pick(CommandContext& ctx, const std::string& name)
    {
        const BlockDefinition* b = ctx.doc.blockNamed(name);
        if (!b) return cont(prompt(ctx), "No block named \"" + name + "\".");
        Document& d = ctx.doc;
        std::vector<ObjectId> ids = d.selected();
        size_t added = 0;
        for (ObjectId id : blockInstances(d, b->id))
            if (const Object* o = d.find(id); o && d.isSelectable(*o) && !d.isSelected(id)) ids.push_back(id), ++added;
        if (!added) return done("No instances of \"" + b->name + "\" to select.");
        d.setSelection(ids);
        return done(count(added, "instance", "instances") + " of \"" + b->name + "\" added to the selection.");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Block", dn::BlockCommand())
DN_COMMAND("BlockEdit", dn::BlockEditCommand())
DN_COMMAND("BlockEditClose", dn::BlockEditCloseCommand())
DN_COMMAND("AddObjectsToBlock", dn::AddObjectsToBlockCommand())
DN_COMMAND("BlockManager", dn::BlockManagerCommand())
DN_COMMAND("BlockInstances", dn::BlockInstancesCommand())
DN_COMMAND("BlockResetScale", dn::BlockResetScaleCommand())
DN_COMMAND("CreateUniqueBlock", dn::CreateUniqueBlockCommand())
DN_COMMAND("SelBlockInstance", dn::SelBlocksCommand(false, "SelBlockInstance"))
DN_COMMAND("SelMirroredBlocks", dn::SelBlocksCommand(true, "SelMirroredBlocks"))
DN_COMMAND("MirroredBlockInstances", dn::SelBlocksCommand(true, "MirroredBlockInstances"))
DN_COMMAND("SelBlockInstanceNamed", dn::SelBlockInstanceNamedCommand())

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AddMissingBlockAttributeKeys, ConvertTextToBlockAttribute, ExportLinkedBlocks, LayerBook, SetPerFaceColorByFacePack
// (docs/commands/blocks_layers_more.md). NestedClippingDrawing is with the clipping drawings
// (ClippingDrawingCommands.cpp).
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>

#include "core/Annotation.h"
#include "core/BlockAttributes.h"
#include "core/Blocks.h"
#include "core/Command.h"
#include "core/FacePacks.h"
#include "core/LayerBook.h"
#include "core/LayerNames.h"
#include "core/Layouts.h"
#include "core/Tr.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name, size_t least = 1)
{
    const std::string t = lower(typed), n = lower(name);
    return t.size() >= least && n.rfind(t, 0) == 0;
}
std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}
std::string withHome(std::string s)
{
    s = trimmed(s);
    if (!s.empty() && s[0] == '~')
        if (const char* home = std::getenv("HOME")) s = home + s.substr(1);  // i18n: not shown
    return s;
}

Prompt selectPrompt(const std::string& text, unsigned kinds, std::vector<OptionState> options = {})
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = kinds;
    p.options = std::move(options);
    return p;
}

template <class Keep>
std::vector<ObjectId> selectedWhere(const Document& doc, Keep keep)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && keep(*o)) out.push_back(id);
    return out;
}

bool isInstance(const Object& o) { return instanceRef(o) != nullptr; }
bool isText(const Object& o) { return ON_Text::Cast(o.geometry.get()) != nullptr; }
bool isSubD(const Object& o) { return ON_SubD::Cast(o.geometry.get()) != nullptr; }

// ---------------------------------------------------------------- AddMissingBlockAttributeKeys

class AddMissingBlockAttributeKeysCommand : public Command {
public:
    const char* name() const override { return "AddMissingBlockAttributeKeys"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto pre = selectedWhere(ctx.doc, isInstance);
        if (!pre.empty()) return act(ctx, pre);
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), tr("Pick block instances, then press Enter."));
        auto ids = selectedWhere(ctx.doc, isInstance);
        if (ids.empty())  // Enter with nothing picked: every instance
            for (const Object& o : ctx.doc.objects())
                if (isInstance(o)) ids.push_back(o.id);
        if (ids.empty()) return cancelled(tr("There are no block instances."));
        return act(ctx, ids);
    }

private:
    static Prompt prompt()
    {
        return selectPrompt(tr("Select block instances to give their missing attribute keys (Enter: all instances)"), SelectBlocks);
    }
    static Step act(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        int keys = 0, instances = 0;
        for (ObjectId id : ids)
            if (const int n = addMissingBlockAttributeKeys(ctx.doc, id)) keys += n, ++instances;
        if (!keys) return done(tr("No keys were missing (%1 instance(s) looked at).", int(ids.size())));
        return done(tr("%1 attribute key(s) added to %2 instance(s), with their default values.", keys, instances));
    }
};

// ---------------------------------------------------------------- ConvertTextToBlockAttribute

class ConvertTextToBlockAttributeCommand : public Command {
public:
    const char* name() const override { return "ConvertTextToBlockAttribute"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto pre = selectedWhere(ctx.doc, isText);
        if (!pre.empty()) return begin(ctx, pre);
        ctx.doc.clearSelection();
        return cont(selectPrompt(tr("Select text to make block attributes of. Press Enter when done"), SelectAnnotations));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_made ? done(summary()) : cancelled();
        if (m_texts.empty()) {
            if (in.kind != Input::Kind::Enter)
                return cont(selectPrompt(tr("Select text to make block attributes of. Press Enter when done"), SelectAnnotations));
            const auto ids = selectedWhere(ctx.doc, isText);
            if (ids.empty()) return cancelled(tr("No text selected."));
            return begin(ctx, ids);
        }
        std::string key = suggested(ctx);
        if (in.kind == Input::Kind::Text) key = trimmed(in.text);
        else if (in.kind != Input::Kind::Enter) return cont(keyPrompt(ctx), tr("Type a key, or press Enter."));
        std::string why;
        if (!convertTextToBlockAttribute(ctx.doc, m_texts[m_at], key, {}, &why)) {
            if (!validAttributeKey(key)) return cont(keyPrompt(ctx), tr("A key cannot be empty or hold quotes, %, < or >."));
            ++m_skipped;
        } else {
            ++m_made;
            m_keys += (m_keys.empty() ? "" : ", ") + key;
        }
        return next(ctx);
    }

private:
    std::vector<ObjectId> m_texts;
    size_t m_at = 0;
    int m_made = 0, m_skipped = 0;
    std::string m_keys;

    Step begin(CommandContext& ctx, std::vector<ObjectId> ids)
    {
        // Texts that are fields already are passed over.
        for (ObjectId id : ids)
            if (blockAttributeFields(annotationText(*ctx.doc.find(id)->geometry)).empty()) m_texts.push_back(id);
            else ++m_skipped;
        if (m_texts.empty()) return cancelled(tr("The selected text is block attributes already."));
        m_at = 0;
        ctx.doc.setSelection({m_texts[0]});
        return cont(keyPrompt(ctx));
    }
    Step next(CommandContext& ctx)
    {
        if (++m_at >= m_texts.size()) {
            ctx.doc.clearSelection();
            return done(summary());
        }
        ctx.doc.setSelection({m_texts[m_at]});
        return cont(keyPrompt(ctx));
    }
    std::string suggested(const CommandContext& ctx) const { return suggestedAttributeKey(*ctx.doc.find(m_texts[m_at])); }
    Prompt keyPrompt(const CommandContext& ctx) const
    {
        Prompt p;
        std::string words = annotationText(*ctx.doc.find(m_texts[m_at])->geometry);
        if (words.size() > 40) words = words.substr(0, 37) + "...";
        std::replace(words.begin(), words.end(), '\n', ' ');
        p.text = tr("Attribute key for \"%1\" (%2 of %3) <%4>", words, int(m_at + 1), int(m_texts.size()), suggested(ctx));
        return p;
    }
    std::string summary() const
    {
        if (!m_made) return tr("No text was changed.");
        std::string msg = tr("%1 text(s) made block attributes: %2.", m_made, m_keys);
        if (m_skipped) msg += " " + tr("%1 passed over (block attributes already).", m_skipped);
        return msg;
    }
};

// ---------------------------------------------------------------- ExportLinkedBlocks

class ExportLinkedBlocksCommand : public Command {
public:
    const char* name() const override { return "ExportLinkedBlocks"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (linkedBlocks(ctx.doc).empty()) return done(tr("There are no linked blocks."));
        if (const auto eq = args.find('='); eq != std::string::npos && isOption(trimmed(args.substr(0, eq)), "Folder"))
            m_folder = withHome(args.substr(eq + 1));
        for (ObjectId id : selectedWhere(ctx.doc, isInstance)) {
            const ON_UUID b = instanceRef(*ctx.doc.find(id))->m_instance_definition_uuid;
            const BlockDefinition* def = ctx.doc.block(b);
            if (def && !def->linkedFile.empty() && std::find(m_blocks.begin(), m_blocks.end(), b) == m_blocks.end()) m_blocks.push_back(b);
        }
        if (m_blocks.empty()) ctx.doc.clearSelection();
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_askingFolder) return m_askingFolder = false, cont(prompt(ctx));
            return cancelled();
        }
        if (m_askingFolder) {
            m_askingFolder = false;
            if (in.kind == Input::Kind::Text) {
                const std::string t = trimmed(in.text);
                m_folder = isOption(t, "Linked", 2) || isOption(t, "Original", 2) ? std::string() : withHome(t);
            }
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            const std::string t = trimmed(in.text);
            if (const auto eq = t.find('='); eq != std::string::npos && isOption(trimmed(t.substr(0, eq)), "Folder")) {
                const std::string v = trimmed(t.substr(eq + 1));
                m_folder = isOption(v, "Linked", 2) || isOption(v, "Original", 2) ? std::string() : withHome(v);
                return cont(prompt(ctx));
            }
            if (isOption(t, "Folder")) return m_askingFolder = true, cont(prompt(ctx));
            return cont(prompt(ctx), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx));
        std::vector<ON_UUID> blocks = m_blocks;
        for (ObjectId id : selectedWhere(ctx.doc, isInstance)) {
            const ON_UUID b = instanceRef(*ctx.doc.find(id))->m_instance_definition_uuid;
            const BlockDefinition* def = ctx.doc.block(b);
            if (def && !def->linkedFile.empty() && std::find(blocks.begin(), blocks.end(), b) == blocks.end()) blocks.push_back(b);
        }
        if (blocks.empty()) blocks = linkedBlocks(ctx.doc);
        return write(ctx, blocks);
    }

private:
    std::vector<ON_UUID> m_blocks;
    std::string m_folder;  // empty: each to its own linked file
    bool m_askingFolder = false;

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_askingFolder) {
            p.text = tr("Folder to write the blocks to (Linked: each to its own linked file) <%1>", m_folder.empty() ? "Linked" : m_folder);
            return p;
        }
        const size_t n = m_blocks.empty() ? linkedBlocks(ctx.doc).size() : m_blocks.size();
        p.text = m_blocks.empty() ? tr("Select linked block instances to export (Enter: all %1 linked blocks)", int(n))
                                  : tr("Press Enter to export %1 linked block(s)", int(n));
        p.selectObjects = true;
        p.selectKinds = SelectBlocks;
        p.options = {{"Folder", m_folder.empty() ? "Linked" : m_folder}};
        return p;
    }
    Step write(CommandContext& ctx, const std::vector<ON_UUID>& blocks)
    {
        std::string written, failed;
        int count = 0;
        for (const ON_UUID& id : blocks) {
            const BlockDefinition* def = ctx.doc.block(id);
            if (!def) continue;
            std::string path = def->linkedFile;
            if (!m_folder.empty()) {
                std::string file = def->name;
                for (char& c : file)
                    if (c == '/' || c == ':' || c == '\\') c = '_';
                path = (std::filesystem::path(m_folder) / (file + ".3dm")).string();
            }
            std::string why;
            if (exportBlock(ctx.doc, id, path, &why)) {
                ++count;
                written += (written.empty() ? "" : ", ") + path;
            } else {
                failed += (failed.empty() ? "" : "; ") + def->name + ": " + (why.empty() ? tr("could not write %1", path) : why);
            }
        }
        std::string msg = count ? tr("%1 linked block(s) written: %2.", count, written) : tr("No linked block was written.");
        if (!failed.empty()) msg += " " + tr("Not written: %1.", failed);
        return count ? done(msg) : cancelled(msg);
    }
};

// ---------------------------------------------------------------- LayerBook

LayerBookOptions& rememberedBook()
{
    static LayerBookOptions o;
    return o;
}

class LayerBookCommand : public Command {
public:
    const char* name() const override { return "LayerBook"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_o = rememberedBook();
        for (size_t at = 0; at < args.size();) {  // options from a macro: "Layers=All View=Front"
            const size_t end = std::min(args.find(' ', at), args.size());
            std::string why;
            if (end > at) typed(args.substr(at, end - at), why);
            at = end + 1;
        }
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt(ctx));
            return cancelled();
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Text) {
                std::string why;
                if (!set(m_asking, trimmed(in.text), why)) return cont(prompt(ctx), why);
            }
            m_asking.clear();
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (typed(trimmed(in.text), why)) return cont(prompt(ctx), why);
            return cont(prompt(ctx), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx));
        rememberedBook() = m_o;
        const size_t old = layerBookPages(ctx.doc).size();
        const auto pages = makeLayerBook(ctx.doc, m_o);
        if (pages.empty()) return cancelled(tr("No layer that is on has objects: no layer book made."));
        ctx.doc.setCurrentPage(pages.front());
        std::string msg = tr("Layer book made: %1 page(s), one a layer, each showing only its layer.", int(pages.size()));
        if (old) msg += " " + tr("The old layer book's %1 page(s) were replaced.", int(old));
        return done(msg);
    }

private:
    LayerBookOptions m_o;
    std::string m_asking;

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_asking == "View") {
            p.text = tr("View of each page <%1>", m_o.view);
            for (const std::string& v : detailViewNames()) p.options.push_back({v, {}});
            return p;
        }
        if (m_asking == "Paper") {
            p.text = tr("Paper size <%1>", m_o.paper);
            for (const PaperSize& s : paperSizes()) p.options.push_back({s.name, {}});
            return p;
        }
        p.text = tr("Press Enter to make the layer book (%1 page(s))", int(layerBookLayers(ctx.doc, m_o.topLevel).size()));
        p.options = {{"Layers", m_o.topLevel ? "TopLevel" : "All"},
                     {"View", m_o.view},
                     {"Paper", m_o.paper},
                     {"Landscape", m_o.landscape ? "Yes" : "No"}};
        return p;
    }
    bool set(const std::string& what, const std::string& v, std::string& why)
    {
        if (what == "View") {
            for (const std::string& n : detailViewNames())
                if (isOption(v, n.c_str(), 2) || lower(v) == lower(n)) return m_o.view = n, true;
            return why = tr("Type one of the views: Top, Front, Right, Perspective ..."), false;
        }
        if (what == "Paper") {
            if (const PaperSize* s = findPaperSize(v)) return m_o.paper = s->name, true;
            return why = tr("Unknown paper size: \"%1\"", v), false;
        }
        if (what == "Layers") {
            if (isOption(v, "TopLevel")) return m_o.topLevel = true, true;
            if (isOption(v, "All")) return m_o.topLevel = false, true;
            return why = tr("Type TopLevel or All."), false;
        }
        if (what == "Landscape") {
            if (isOption(v, "Yes")) return m_o.landscape = true, true;
            if (isOption(v, "No")) return m_o.landscape = false, true;
            return why = tr("Type Yes or No."), false;
        }
        return false;
    }
    bool typed(const std::string& t, std::string& why)
    {
        if (const auto eq = t.find('='); eq != std::string::npos) {
            const std::string k = trimmed(t.substr(0, eq)), v = trimmed(t.substr(eq + 1));
            for (const char* n : {"Layers", "View", "Paper", "Landscape"})
                if (lower(k) == lower(n)) return set(n, v, why) || true;
            return false;
        }
        if (isOption(t, "Layers", 2)) return m_o.topLevel = !m_o.topLevel, true;
        if (isOption(t, "Landscape", 2)) return m_o.landscape = !m_o.landscape, true;
        if (isOption(t, "View")) return m_asking = "View", true;
        if (isOption(t, "Paper")) return m_asking = "Paper", true;
        return false;
    }
};

// ---------------------------------------------------------------- SetPerFaceColorByFacePack

class SetPerFaceColorByFacePackCommand : public Command {
public:
    const char* name() const override { return "SetPerFaceColorByFacePack"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_clear = isOption(trimmed(args), "Clear", 2);
        const auto pre = selectedWhere(ctx.doc, isSubD);
        if (!pre.empty()) {
            // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name are given first.
            if (!ctx.optionsWaiting) return act(ctx, pre);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const std::string t = trimmed(in.text);
            if (isOption(t, "Clear", 2)) return m_clear = !m_clear, cont(prompt());
            if (lower(t) == "clear=yes") return m_clear = true, cont(prompt());
            if (lower(t) == "clear=no") return m_clear = false, cont(prompt());
            return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), tr("Pick SubD objects, then press Enter."));
        const auto ids = selectedWhere(ctx.doc, isSubD);
        if (ids.empty()) return cancelled(tr("No SubD selected."));
        return act(ctx, ids);
    }

private:
    bool m_clear = false;
    Prompt prompt() const
    {
        return selectPrompt(m_clear ? tr("Select SubD objects to take the face colours off. Press Enter when done")
                                    : tr("Select SubD objects to colour by face pack. Press Enter when done"),
                            SelectSubD, {{"Clear", m_clear ? "Yes" : "No"}});
    }
    Step act(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        int changed = 0;
        unsigned packs = 0;
        for (ObjectId id : ids) {
            const auto* s = ON_SubD::Cast(ctx.doc.find(id)->geometry.get());
            if (m_clear) {
                if (auto c = subdWithoutFaceColours(*s); c && ctx.doc.replace(id, *c)) ++changed;
                continue;
            }
            unsigned n = 0;
            if (auto c = subdColouredByFacePack(*s, &n); c && ctx.doc.replace(id, *c)) ++changed, packs += n;
        }
        if (m_clear) return changed ? done(tr("Face colours taken off %1 SubD object(s).", changed)) : done(tr("The SubD objects had no face colours."));
        return done(tr("%1 SubD object(s) coloured by face pack: %2 pack(s).", changed, int(packs)));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("AddMissingBlockAttributeKeys", dn::AddMissingBlockAttributeKeysCommand())
DN_COMMAND("ConvertTextToBlockAttribute", dn::ConvertTextToBlockAttributeCommand())
DN_COMMAND("ExportLinkedBlocks", dn::ExportLinkedBlocksCommand())
DN_COMMAND("LayerBook", dn::LayerBookCommand())
DN_COMMAND("SetPerFaceColorByFacePack", dn::SetPerFaceColorByFacePackCommand())

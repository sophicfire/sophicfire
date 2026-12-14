// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Block attributes and linked blocks (docs/commands/blocks_layers_more.md).
#include "core/BlockAttributes.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <functional>
#include <set>

#include "core/Annotation.h"
#include "core/Blocks.h"
#include "core/File3dm.h"

namespace dn {

namespace {

const std::string kOpen = "%<BlockAttributeText(";
const std::string kClose = ")>%";

// The quoted strings between the brackets: "a","b","c" (spaces between them allowed).
std::vector<std::string> quotedParts(const std::string& s)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (true) {
        const size_t q = s.find('"', at);
        if (q == std::string::npos) break;
        const size_t e = s.find('"', q + 1);
        if (e == std::string::npos) break;
        out.push_back(s.substr(q + 1, e - q - 1));
        at = e + 1;
    }
    return out;
}

std::string clean(std::string s)
{
    std::erase_if(s, [](char c) { return c == '"' || c == '\n' || c == '\r'; });
    return s;
}

// Each field in `text`: where it starts, its length, what it says.
struct Found {
    size_t at = 0, length = 0;
    BlockAttributeField field;
};
std::vector<Found> findFields(const std::string& text)
{
    std::vector<Found> out;
    size_t at = 0;
    while ((at = text.find(kOpen, at)) != std::string::npos) {
        const size_t end = text.find(kClose, at + kOpen.size());
        if (end == std::string::npos) break;
        const auto parts = quotedParts(text.substr(at + kOpen.size(), end - at - kOpen.size()));
        Found f;
        f.at = at;
        f.length = end + kClose.size() - at;
        if (!parts.empty()) {
            f.field.key = parts[0];
            f.field.prompt = parts.size() > 1 ? parts[1] : parts[0];
            f.field.value = parts.size() > 2 ? parts[2] : std::string();
            out.push_back(f);
        }
        at = end + kClose.size();
    }
    return out;
}

const std::string* valueOf(const std::vector<std::pair<std::string, std::string>>& strings, const std::string& key)
{
    for (const auto& [k, v] : strings)
        if (k == key) return &v;
    return nullptr;
}

}  // namespace

std::string blockAttributeFieldText(const BlockAttributeField& f)
{
    return kOpen + "\"" + clean(f.key) + "\",\"" + clean(f.prompt.empty() ? f.key : f.prompt) + "\",\"" + clean(f.value) + "\"" + kClose;
}

std::vector<BlockAttributeField> blockAttributeFields(const std::string& text)
{
    std::vector<BlockAttributeField> out;
    for (const Found& f : findFields(text))
        if (std::none_of(out.begin(), out.end(), [&](const BlockAttributeField& e) { return e.key == f.field.key; }))
            out.push_back(f.field);
    return out;
}

std::string expandBlockAttributeFields(const std::string& text, const std::vector<std::pair<std::string, std::string>>* attributes)
{
    if (text.find(kOpen) == std::string::npos) return text;
    std::string out;
    size_t from = 0;
    for (const Found& f : findFields(text)) {
        out += text.substr(from, f.at - from);
        const std::string* v = attributes ? valueOf(*attributes, f.field.key) : nullptr;
        out += v ? *v : f.field.value;
        from = f.at + f.length;
    }
    return out + text.substr(from);
}

std::vector<BlockAttributeField> blockAttributeKeys(const Document& doc, const ON_UUID& block)
{
    std::vector<BlockAttributeField> out;
    const BlockDefinition* def = doc.block(block);
    if (!def) return out;
    for (const BlockMember& m : def->members) {
        if (!m.object.geometry) continue;
        for (const BlockAttributeField& f : blockAttributeFields(annotationText(*m.object.geometry)))
            if (std::none_of(out.begin(), out.end(), [&](const BlockAttributeField& e) { return e.key == f.key; })) out.push_back(f);
    }
    return out;
}

int addMissingBlockAttributeKeys(Document& doc, ObjectId instance)
{
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    if (!ref) return 0;
    auto strings = o->userStrings;
    int added = 0;
    for (const BlockAttributeField& f : blockAttributeKeys(doc, ref->m_instance_definition_uuid))
        if (!valueOf(strings, f.key)) strings.emplace_back(f.key, f.value), ++added;
    if (added) doc.setObjectUserStrings(instance, std::move(strings));
    return added;
}

std::string suggestedAttributeKey(const Object& text)
{
    std::string from = text.name;
    if (from.empty() && text.geometry) from = annotationText(*text.geometry);
    if (const size_t nl = from.find('\n'); nl != std::string::npos) from = from.substr(0, nl);
    std::string key;
    for (unsigned char c : from) {
        if (std::isalnum(c) || c == '_' || c == '-' || c >= 0x80) key += char(c);
        if (key.size() >= 31) break;
    }
    // Not cut inside a UTF-8 letter.
    while (!key.empty() && (static_cast<unsigned char>(key.back()) & 0xC0) == 0x80) {
        size_t start = key.size() - 1;
        while (start > 0 && (static_cast<unsigned char>(key[start]) & 0xC0) == 0x80) --start;
        const unsigned char lead = static_cast<unsigned char>(key[start]);
        const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (key.size() - start == need) break;
        key.erase(start);
    }
    return key.empty() ? "Attribute" : key;
}

bool validAttributeKey(const std::string& key)
{
    if (key.empty()) return false;
    return key.find_first_of("\"%<>\n\r") == std::string::npos;
}

bool convertTextToBlockAttribute(Document& doc, ObjectId text, const std::string& key, const std::string& prompt, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    const Object* o = doc.find(text);
    if (!o || !o->geometry || !ON_Text::Cast(o->geometry.get())) return fail("That is not a text.");
    if (!validAttributeKey(key)) return fail("A key cannot be empty or hold quotes, %, < or >.");
    const std::string words = annotationText(*o->geometry);
    if (!blockAttributeFields(words).empty()) return fail("That text is a block attribute already.");
    BlockAttributeField f{key, prompt.empty() ? key : prompt, words};
    // One line: a field's default keeps no line breaks.
    std::replace(f.value.begin(), f.value.end(), '\n', ' ');
    auto g = withText(*o->geometry, blockAttributeFieldText(f));
    if (!g) return fail("The text could not be changed.");
    return doc.replace(text, *g);
}

// ---------------------------------------------------------------- linked blocks

std::vector<ON_UUID> linkedBlocks(const Document& doc)
{
    std::vector<ON_UUID> out;
    for (const BlockDefinition& b : doc.blocks())
        if (!b.linkedFile.empty()) out.push_back(b.id);
    return out;
}

void blockAsDocument(const Document& doc, const ON_UUID& block, Document& out)
{
    out.reset(doc.layers(), 0);
    out.setUnits(doc.units());
    out.setAbsoluteTolerance(doc.absoluteTolerance());
    out.setLinetypes(doc.linetypes());
    const BlockDefinition* def = doc.block(block);
    if (!def) return;
    // The blocks it uses, at any depth (kept under their ids).
    std::set<std::string> seen;
    std::function<void(const BlockDefinition&)> bring = [&](const BlockDefinition& b) {
        for (const BlockMember& m : b.members) {
            const ON_InstanceRef* r = m.object.geometry ? ON_InstanceRef::Cast(m.object.geometry.get()) : nullptr;
            if (!r) continue;
            const BlockDefinition* inner = doc.block(r->m_instance_definition_uuid);
            char buf[64];
            if (!inner || seen.count(ON_UuidToString(inner->id, buf))) continue;
            seen.insert(ON_UuidToString(inner->id, buf));
            BlockDefinition copy = *inner;
            copy.linkedFile.clear();
            copy.linked = false;
            out.setBlock(copy);
            bring(*inner);
        }
    };
    bring(*def);
    for (const BlockMember& m : def->members) {
        if (!m.object.geometry) continue;
        const ObjectId id = out.add(*m.object.geometry, m.object.layer, &m.object.frame, true);
        if (!id) continue;
        if (!m.object.name.empty()) out.setObjectName(id, m.object.name);
        if (m.object.color != ON_Color::UnsetColor) out.setObjectColor(id, m.object.color);
        if (m.object.linetype >= 0) out.setObjectLinetype(id, m.object.linetype);
        if (!m.object.userStrings.empty()) out.setObjectUserStrings(id, m.object.userStrings);
    }
    out.clearUndo();
}

bool exportBlock(const Document& doc, const ON_UUID& block, const std::string& path, std::string* why)
{
    if (!doc.block(block)) {
        if (why) *why = "No such block.";
        return false;
    }
    std::error_code ec;
    const auto dir = std::filesystem::path(path).parent_path();
    if (!dir.empty()) std::filesystem::create_directories(dir, ec);
    Document out;
    blockAsDocument(doc, block, out);
    return write3dm(out, path, why);
}

}  // namespace dn

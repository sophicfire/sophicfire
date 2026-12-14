// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/PausedDomains.h"

#include "core/FormStyle.h"
#include "core/Tr.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>

#include "core/nodes/Json.h"

namespace dn::paused {

namespace {

// Built in from data/mcp/paused_domains.json by CMake.
const char* builtInText()
{
    static const char* text =
#include "core/PausedDomainsData.inc"
        ;
    return text;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A command name as typed: - _ ! ' in front dropped (as the command line does).
std::string bare(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    while (b < e && (s[b] == '-' || s[b] == '_' || s[b] == '!' || s[b] == '\'')) ++b;
    return s.substr(b, e - b);
}

std::vector<Item> items(const json::Value& d, const char* key)
{
    std::vector<Item> out;
    const json::Value* v = d.get(key);
    if (!v || !v->isArray()) return out;
    for (const json::Value& i : v->items) {
        if (i.isString()) out.push_back({i.s, {}, {}});
        else if (i.isObject() && !i.str("name").empty()) out.push_back({i.str("name"), i.str("id"), i.str("why")});
    }
    return out;
}

struct Loaded {
    std::string message;
    std::vector<Domain> domains;
};

Loaded parse(const std::string& text)
{
    Loaded l;
    l.message = "{name} is paused for AI clients ({why}); {instead}";
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return l;
    if (const std::string m = v->str("message"); !m.empty()) l.message = m;
    const json::Value* ds = v->get("domains");
    if (!ds || !ds->isArray()) return l;
    for (const json::Value& d : ds->items) {
        if (!d.isObject()) continue;
        Domain x;
        x.id = d.str("id");
        x.title = d.str("title");
        x.why = d.str("why");
        x.instead = d.str("instead");
        x.commands = items(d, "commands");
        x.tools = items(d, "tools");
        x.checkItems = items(d, "check_items");
        x.styleKinds = items(d, "style_kinds");
        x.intentOps = items(d, "intent_ops");
        x.referenceImageOps = items(d, "reference_image_ops");
        x.guideTopics = items(d, "guide_topics");
        x.nodeKinds = items(d, "node_kinds");
        x.assetKinds = items(d, "asset_kinds");
        x.formStyles = items(d, "form_styles");
        if (const json::Value* h = d.get("hidden_in_ui"); h && h->isBool()) x.hiddenInUi = h->b;
        l.domains.push_back(std::move(x));
    }
    return l;
}

std::unique_ptr<Loaded>& loaded()
{
    static std::unique_ptr<Loaded> l;
    if (!l) {
        // Tests of the paused domains' own MCP paths (tests/mcp/test_cloth_63*_live.py ...): DNURBS_PAUSED_DOMAINS_FILE names
        // a file read instead (the test instance's and its bridge's environment; an AI client cannot set it).
        std::string text = builtInText();
        if (const char* path = std::getenv("DNURBS_PAUSED_DOMAINS_FILE"); path && *path) {
            std::ifstream f(path, std::ios::binary);
            if (f) text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        l = std::make_unique<Loaded>(parse(text));
    }
    return l;
}

const Domain* byList(const std::string& name, std::vector<Item> Domain::*list)
{
    const std::string k = lower(name);
    if (k.empty()) return nullptr;
    for (const Domain& d : domains())
        for (const Item& i : d.*list)
            if (lower(i.name) == k) return &d;
    return nullptr;
}

const Item* commandItem(const std::string& nameOrId, const Domain** in)
{
    const std::string k = lower(bare(nameOrId));
    if (k.empty()) return nullptr;
    for (const Domain& d : domains())
        for (const Item& i : d.commands)
            if (lower(i.name) == k || (!i.id.empty() && lower(i.id) == k)) {
                if (in) *in = &d;
                return &i;
            }
    return nullptr;
}

}  // namespace

const std::vector<Domain>& domains() { return loaded()->domains; }

void setForTest(const std::string& json)
{
    loaded() = std::make_unique<Loaded>(parse(json.empty() ? std::string(builtInText()) : json));
}

const Domain* commandDomain(const std::string& nameOrId)
{
    const Domain* d = nullptr;
    commandItem(nameOrId, &d);
    return d;
}

bool commandPaused(const std::string& nameOrId) { return commandDomain(nameOrId) != nullptr; }

std::string commandName(const std::string& nameOrId)
{
    const Item* i = commandItem(nameOrId, nullptr);
    return i ? i->name : std::string();
}

const Domain* toolDomain(const std::string& tool) { return byList(tool, &Domain::tools); }
const Domain* checkItemDomain(const std::string& item) { return byList(item, &Domain::checkItems); }
const Domain* styleKindDomain(const std::string& kind) { return byList(kind, &Domain::styleKinds); }
const Domain* intentOpDomain(const std::string& op) { return byList(op, &Domain::intentOps); }
const Domain* referenceImageOpDomain(const std::string& op) { return byList(op, &Domain::referenceImageOps); }
const Domain* guideTopicDomain(const std::string& topic) { return byList(topic, &Domain::guideTopics); }
const Domain* assetKindDomain(const std::string& kind) { return byList(kind, &Domain::assetKinds); }
const Domain* formStyleDomain(const std::string& id) { return byList(id, &Domain::formStyles); }

const Domain* formStyleNamedIn(const std::string& text, std::string* name)
{
    const std::string t = lower(text);
    for (const Domain& d : domains())
        for (const Item& i : d.formStyles) {
            std::vector<std::string> words{lower(i.name)};
            json::Value s;
            std::string why;
            if (dn::style::forms().resolve(i.name, s, why)) {
                words.push_back(lower(dn::style::text(s, "about", "name")));
                words.push_back(lower(dn::style::text(s, "about", "name_zh")));
            }
            for (const std::string& w : words)
                if (w.size() >= 4 && t.find(w) != std::string::npos) {
                    if (name) *name = i.name;
                    return &d;
                }
        }
    return nullptr;
}

const Domain* nodeKindDomain(const std::string& key)
{
    const std::string k = lower(key);
    if (k.empty()) return nullptr;
    if (k.rfind("cmd:", 0) == 0) return commandDomain(k.substr(4));
    for (const Domain& d : domains())
        for (const Item& i : d.nodeKinds) {
            const std::string n = lower(i.name);
            if (n.size() > 2 && n.compare(n.size() - 2, 2, ".*") == 0) {
                if (k.size() > n.size() - 1 && k.compare(0, n.size() - 1, n, 0, n.size() - 1) == 0) return &d;
            } else if (n == k) {
                return &d;
            }
        }
    return nullptr;
}

std::string message(const std::string& name, const Domain& d)
{
    std::string m = loaded()->message;
    auto put = [&m](const std::string& field, const std::string& value) {
        for (size_t at = m.find(field); at != std::string::npos; at = m.find(field, at + value.size())) m.replace(at, field.size(), value);
    };
    put("{name}", name);
    put("{why}", d.why.empty() ? "not ready yet" : d.why);
    put("{instead}", d.instead);
    while (!m.empty() && (m.back() == ' ' || m.back() == ';')) m.pop_back();
    return m;
}

std::string commandMessage(const std::string& nameOrId)
{
    const Domain* d = nullptr;
    const Item* i = commandItem(nameOrId, &d);
    return i ? message(i->name, *d) : std::string();
}

const Domain* commandHiddenInUi(const std::string& nameOrId)
{
    const Domain* d = commandDomain(nameOrId);
    return d && d->hiddenInUi ? d : nullptr;
}

const Domain* formStyleHiddenInUi(const std::string& id)
{
    const Domain* d = formStyleDomain(id);
    return d && d->hiddenInUi ? d : nullptr;
}

const Domain* nodeKindHiddenInUi(const std::string& key)
{
    const Domain* d = nodeKindDomain(key);
    return d && d->hiddenInUi ? d : nullptr;
}

std::string droppedNotice(const std::string& nameOrId)
{
    const Domain* d = nullptr;
    const Item* i = commandItem(nameOrId, &d);
    if (!i || !d->hiddenInUi) return {};
    return tr("%1: %2 is dropped and hidden from the interface; the command still runs.", i->name, d->title);
}

std::string firstPausedCommandIn(const std::string& lines)
{
    size_t start = 0;
    while (start <= lines.size()) {
        size_t end = lines.find('\n', start);
        if (end == std::string::npos) end = lines.size();
        std::string line = lines.substr(start, end - start);
        size_t b = 0;
        while (b < line.size() && std::isspace(static_cast<unsigned char>(line[b]))) ++b;
        if (b < line.size() && line[b] != ';' && line[b] != '#') {
            size_t e = b;
            while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]))) ++e;
            if (const Item* i = commandItem(line.substr(b, e - b), nullptr)) return i->name;
        }
        if (end == lines.size()) break;
        start = end + 1;
    }
    return {};
}

std::vector<std::string> pausedCommandNames()
{
    std::vector<std::string> out;
    for (const Domain& d : domains())
        for (const Item& i : d.commands) out.push_back(i.name);
    return out;
}

}  // namespace dn::paused

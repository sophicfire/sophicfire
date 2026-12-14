// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57 (docs/commands/batch57_plan.md): the drawings and sheets of a document, kept in its text DNURBS.Drawings.
#include <cstdio>

#include "core/ArchDrawings.h"
#include "core/ArchDrawingsImpl.h"
#include "core/Document.h"
#include "core/NamedItems.h"

namespace dn::drawings {

using namespace detail;

int Set::findView(const std::string& name) const
{
    const std::string n = lower(name);
    for (size_t i = 0; i < views.size(); ++i)
        if (lower(views[i].name) == n) return int(i);
    return -1;
}

int Set::findSheet(const std::string& name) const
{
    const std::string n = lower(name);
    for (size_t i = 0; i < sheets.size(); ++i)
        if (lower(sheets[i].name) == n) return int(i);
    return -1;
}

json::Value setJson(const Set& s)
{
    json::Value o = json::Value::object();
    json::Value vs = json::Value::array();
    for (const auto& v : s.views) vs.push(viewJson(v));
    o.set("views", vs);
    if (!s.sheets.empty()) {
        json::Value ss = json::Value::array();
        for (const auto& x : s.sheets) ss.push(sheetJson(x));
        o.set("sheets", ss);
    }
    if (!s.project.empty()) o.set("project", json::Value::string(s.project));
    return o;
}

std::optional<Set> parseSet(const json::Value& v, std::string* why)
{
    if (!v.isObject()) {
        if (why) *why = "the drawings are an object {views, sheets}";
        return std::nullopt;
    }
    Set s;
    if (const auto* vs = v.get("views"); vs && vs->isArray())
        for (const auto& x : vs->items) {
            View view;
            if (!parseView(x, view, why)) return std::nullopt;
            s.views.push_back(view);
        }
    if (const auto* ss = v.get("sheets"); ss && ss->isArray())
        for (const auto& x : ss->items) {
            SheetDef sheet;
            if (!parseSheet(x, sheet, why)) return std::nullopt;
            s.sheets.push_back(sheet);
        }
    if (const auto* p = v.get("project"); p && p->isString()) s.project = p->s;
    return s;
}

Set read(const Document& doc)
{
    bool found = false;
    const std::string text = documentTextValue(doc, kKey, &found);
    if (!found || text.empty()) return {};
    const auto v = json::parse(text);
    if (!v) return {};
    auto s = parseSet(*v);
    return s ? *s : Set{};
}

void store(Document& doc, const Set& s, const std::string& step)
{
    const bool empty = s.views.empty() && s.sheets.empty() && s.project.empty();
    doc.changeDocumentText(kKey, empty ? std::string() : json::write(setJson(s)), step);
}

std::string freeName(const Set& s, const std::string& base)
{
    const std::string b = base.empty() ? "Drawing" : base;
    if (s.findView(b) < 0 && s.findSheet(b) < 0) return b;
    for (int i = 2;; ++i) {
        const std::string n = b + " " + std::to_string(i);
        if (s.findView(n) < 0 && s.findSheet(n) < 0) return n;
    }
}

}  // namespace dn::drawings

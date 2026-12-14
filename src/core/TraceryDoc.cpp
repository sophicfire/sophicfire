// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47A: construction step graphs kept in a document (core/TraceryDoc.h).
#include "core/TraceryDoc.h"

#include <map>
#include <set>

#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/nodes/Json.h"

namespace dn::tracery {

std::vector<std::string> graphNames(const Document& doc)
{
    std::vector<std::string> out;
    const std::string prefix = kTextPrefix;
    for (const auto& [k, v] : doc.named().documentText)
        if (k.rfind(prefix, 0) == 0 && k.size() > prefix.size()) out.push_back(k.substr(prefix.size()));
    return out;
}

std::optional<Graph> loadGraph(const Document& doc, const std::string& name, std::string* why)
{
    bool found = false;
    const std::string text = documentTextValue(doc, kTextPrefix + name, &found);
    if (!found || text.empty()) {
        if (why) *why = "no tracery graph " + name;
        return std::nullopt;
    }
    std::string w;
    auto v = json::parse(text, &w);
    if (!v) {
        if (why) *why = "graph " + name + " does not read: " + w;
        return std::nullopt;
    }
    auto g = fromJson(*v, why);
    if (g) g->name = name;
    return g;
}

namespace {

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

std::pair<std::string, std::string> productOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    const std::string v = userString(*o, kObjectKey);
    const size_t bar = v.find('|');
    if (bar == std::string::npos) return {};
    return {v.substr(0, bar), v.substr(bar + 1)};
}

std::vector<std::pair<ObjectId, std::string>> productObjects(const Document& doc, const std::string& name)
{
    std::vector<std::pair<ObjectId, std::string>> out;
    const std::string prefix = name + "|";
    for (const Object& o : doc.objects()) {
        const std::string v = userString(o, kObjectKey);
        if (v.rfind(prefix, 0) == 0) out.emplace_back(o.id, v.substr(prefix.size()));
    }
    return out;
}

ApplyResult applyGraph(Document& doc, Graph g, const std::string& step, int layer)
{
    ApplyResult res;
    res.eval = evaluate(g);
    g.last = res.eval.last;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    doc.changeDocumentText(kTextPrefix + g.name, json::write(toJson(g)), step);
    std::map<std::string, ObjectId> existing;
    for (const auto& [id, key] : productObjects(doc, g.name)) existing.emplace(key, id);
    std::set<std::string> made;
    for (size_t i = 0; i < res.eval.products.size(); ++i) {
        const ProductResult& pr = res.eval.products[i];
        if (pr.status != Status::Ok) {
            // the last valid curves stay as they are
            const std::string prefix = pr.name;
            for (const auto& [key, id] : existing) {
                const std::string base = key.substr(0, key.find_first_of("#/~"));
                if (base == prefix) {
                    made.insert(key);
                    ++res.kept;
                    res.objects.push_back(id);
                }
            }
            continue;
        }
        for (const ProductCurve& c : pr.curves) {
            const ON_NurbsCurve nc = toNurbs(g, c);
            made.insert(c.key);
            auto it = existing.find(c.key);
            if (it != existing.end()) {
                if (doc.replace(it->second, nc)) ++res.replaced;
                res.objects.push_back(it->second);
                continue;
            }
            const ObjectId id = doc.add(nc, layer);
            if (!id) continue;
            doc.setObjectUserStrings(id, {{kObjectKey, g.name + "|" + c.key}});
            res.objects.push_back(id);
            ++res.added;
        }
    }
    for (const auto& [key, id] : existing)
        if (!made.count(key)) {
            doc.remove(id);
            ++res.removed;
        }
    if (own) doc.endUndo();
    res.graph = std::move(g);
    std::string s = "Tracery " + res.graph.name + ": " + std::to_string(res.graph.items.size()) + " steps, " +
                    std::to_string(res.objects.size()) + " curves";
    if (res.added) s += ", " + std::to_string(res.added) + " added";
    if (res.removed) s += ", " + std::to_string(res.removed) + " removed";
    if (!res.eval.ok()) {
        const ItemResult* f = res.eval.item(res.eval.firstFailure);
        s += ". Step " + res.eval.firstFailure + " failed" + (f && !f->why.empty() ? ": " + f->why : std::string());
        if (res.kept) s += "; " + std::to_string(res.kept) + " curves keep their last valid shape";
    }
    for (const ProductResult& p : res.eval.products)
        if (p.status == Status::Failed || p.status == Status::Error) s += ". Product " + p.name + ": " + p.why;
    res.summary = s + ".";
    return res;
}

bool deleteGraph(Document& doc, const std::string& name, const std::string& step)
{
    bool found = false;
    documentTextValue(doc, kTextPrefix + name, &found);
    if (!found) return false;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    for (const auto& [id, key] : productObjects(doc, name)) doc.remove(id);
    doc.changeDocumentText(kTextPrefix + name, "", step);
    if (own) doc.endUndo();
    return true;
}

int explodeGraph(Document& doc, const std::string& name, const std::string& step)
{
    bool found = false;
    documentTextValue(doc, kTextPrefix + name, &found);
    if (!found) return -1;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    int n = 0;
    for (const auto& [id, key] : productObjects(doc, name)) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::vector<std::pair<std::string, std::string>> keep;
        for (const auto& kv : o->userStrings)
            if (kv.first != kObjectKey) keep.push_back(kv);
        doc.setObjectUserStrings(id, keep);
        ++n;
    }
    doc.changeDocumentText(kTextPrefix + name, "", step);
    if (own) doc.endUndo();
    return n;
}

void writeGraphs(const Document& doc, ONX_Model& model)
{
    const std::string prefix = kTextPrefix;
    for (const auto& [k, v] : doc.named().documentText) {
        if (k.rfind(prefix, 0) != 0 || v.empty()) continue;
        ON_wString key, value;
        key = ON_wString(ON_String(k.c_str()));  // the names are ASCII
        value = ON_wString(ON_String(v.c_str()));  // UTF-8 text to wide
        model.SetDocumentUserString(key, value);
    }
}

void readGraphs(Document& doc, const ONX_Model& model)
{
    ON_ClassArray<ON_UserString> strings;
    model.GetDocumentUserStrings(strings);
    const std::string prefix = kTextPrefix;
    for (int i = 0; i < strings.Count(); ++i) {
        const ON_String k8(strings[i].m_key), v8(strings[i].m_string_value);
        const std::string k = k8.Array() ? k8.Array() : "", v = v8.Array() ? v8.Array() : "";
        if (k.rfind(prefix, 0) != 0 || k.size() == prefix.size() || v.empty()) continue;
        setDocumentText(doc, k, v);
    }
}

std::string report(const Graph& g, const Evaluation& e)
{
    std::string s;
    for (size_t i = 0; i < g.items.size() && i < e.items.size(); ++i) {
        const ItemResult& r = e.items[i].second;
        s += "  " + itemLine(g.items[i]);
        if (r.status == Status::Blocked) s += "   -- blocked by " + r.blockedBy;
        else if (r.status != Status::Ok) s += std::string("   -- ") + (r.status == Status::Failed ? "FAILED: " : "ERROR: ") + r.why;
        else if (r.ambiguous) s += "   -- " + r.choice;
        s += "\n";
    }
    for (size_t i = 0; i < g.products.size() && i < e.products.size(); ++i) {
        const ProductResult& p = e.products[i];
        s += "  " + productLine(g.products[i]);
        if (p.status == Status::Ok) s += "   -- " + std::to_string(p.curves.size()) + " curve(s)";
        else if (p.status == Status::Blocked) s += "   -- blocked by " + p.blockedBy;
        else s += "   -- " + std::string(statusName(p.status)) + ": " + p.why;
        s += "\n";
    }
    return s;
}

}  // namespace dn::tracery

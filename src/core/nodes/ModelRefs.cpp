// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/ModelRefs.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <set>

#include "core/nodes/ModelContent.h"
#include "core/nodes/NodeValue.h"

namespace dn::nodes {

bool refsByQuery(const Node& n) { return !n.prop(kRefName).empty() || !n.prop(kRefLayer).empty() || !n.prop(kRefType).empty(); }

namespace {

bool typeMatches(const std::string& pattern, const ON_Geometry& g)
{
    if (pattern.empty()) return true;
    const std::string k = geometryKind(g);
    if (model::wildcard(pattern, k)) return true;
    // "Curves", "meshes": a plural reads as the kind.
    std::string p = pattern;
    if (p.size() > 2 && (p.back() == 's' || p.back() == 'S')) {
        p.pop_back();
        if (model::wildcard(p, k)) return true;
        if (p.size() > 1 && (p.back() == 'e' || p.back() == 'E') && model::wildcard(p.substr(0, p.size() - 1), k)) return true;
    }
    return false;
}

std::string plural(const std::string& kind, int n)
{
    std::string w = kind;
    std::transform(w.begin(), w.end(), w.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (w == "subd") w = "SubD";
    if (w == "geometry") w = "other object";
    if (n == 1) return w;
    if (w == "mesh") return "meshes";
    return w + "s";
}

}  // namespace

std::vector<const Object*> queryModelObjects(const Document& doc, const std::string& name, const std::string& layer, const std::string& type)
{
    std::vector<const Object*> out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || o.space != ON_nil_uuid) continue;  // page objects (layouts) left out
        if (!name.empty() && !model::wildcard(name, o.name)) continue;
        if (!layer.empty()) {
            const std::string path = model::layerPath(doc, o.layer);
            const std::string plain = o.layer >= 0 && o.layer < int(doc.layers().size()) ? doc.layers()[size_t(o.layer)].name : std::string();
            // A layer and everything inside it: "Facade" takes "Facade::Glass" too.
            if (!model::wildcard(layer, path) && !model::wildcard(layer, plain) && !model::wildcard(layer + "::*", path)) continue;
        }
        if (!typeMatches(type, *o.geometry)) continue;
        out.push_back(&o);
    }
    return out;
}

std::vector<const Object*> referencedObjects(const Node& n, const Document& doc, int* missing)
{
    if (missing) *missing = 0;
    if (refsByQuery(n)) return queryModelObjects(doc, n.prop(kRefName), n.prop(kRefLayer), n.prop(kRefType));
    std::vector<const Object*> out;
    for (const std::string& u : n.refs) {
        const ON_UUID id = ON_UuidFromString(u.c_str());
        const Object* o = ON_UuidIsNil(id) ? nullptr : doc.findUuid(id);
        if (o && o->geometry) out.push_back(o);
        else if (missing) ++*missing;
    }
    return out;
}

std::string objectUuidText(const Object& o)
{
    char buf[64] = {};
    ON_UuidToString(o.uuid, buf);
    return std::string("{") + buf + "}";
}

std::vector<std::string> uuidsOf(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<std::string> out;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) out.push_back(objectUuidText(*o));
    return out;
}

namespace {
// UUIDs compared as UUIDs (with or without braces, any case).
std::string uuidKey(const std::string& u)
{
    const ON_UUID id = ON_UuidFromString(u.c_str());
    char buf[64] = {};
    ON_UuidToString(id, buf);
    return buf;
}
}  // namespace

std::vector<std::string> editRefs(const std::vector<std::string>& now, const std::vector<std::string>& given, RefEdit how)
{
    if (how == RefEdit::Replace) return given;
    std::set<std::string> giv;
    for (const auto& g : given) giv.insert(uuidKey(g));
    std::vector<std::string> out;
    std::set<std::string> have;
    for (const auto& u : now)
        if (how == RefEdit::Add || !giv.count(uuidKey(u)))
            if (have.insert(uuidKey(u)).second) out.push_back(u);
    if (how == RefEdit::Add)
        for (const auto& g : given)
            if (have.insert(uuidKey(g)).second) out.push_back(g);
    return out;
}

std::vector<std::string> presentRefs(const std::vector<std::string>& refs, const Document& doc)
{
    std::vector<std::string> out;
    for (const auto& u : refs) {
        const ON_UUID id = ON_UuidFromString(u.c_str());
        if (!ON_UuidIsNil(id) && doc.findUuid(id)) out.push_back(u);
    }
    return out;
}

RefSummary summarizeRefs(const Node& n, const Document& doc, std::vector<ObjectId>* ids)
{
    RefSummary s;
    const auto objs = referencedObjects(n, doc, &s.missing);
    s.count = int(objs.size());
    for (const Object* o : objs) {
        if (ids) ids->push_back(o->id);
        const std::string k = geometryKind(*o->geometry);
        auto it = std::find_if(s.kinds.begin(), s.kinds.end(), [&](const auto& p) { return p.first == k; });
        if (it == s.kinds.end()) s.kinds.emplace_back(k, 1);
        else ++it->second;
    }
    if (refsByQuery(n)) {
        std::string by;
        auto add = [&](const char* what, const char* key) {
            if (const std::string v = n.prop(key); !v.empty()) by += (by.empty() ? "" : ", ") + std::string(what) + " " + v;
        };
        add("name", kRefName);
        add("layer", kRefLayer);
        add("type", kRefType);
        s.by = by;
    }
    std::string text;
    if (s.count == 0) text = s.missing ? "nothing left" : (s.by.empty() ? "nothing yet" : "no objects match");
    else {
        text = std::to_string(s.count) + (s.count == 1 ? " object: " : " objects: ");
        for (size_t i = 0; i < s.kinds.size(); ++i)
            text += (i ? ", " : "") + std::to_string(s.kinds[i].second) + " " + plural(s.kinds[i].first, s.kinds[i].second);
    }
    if (!s.by.empty()) text = "by " + s.by + ": " + text;
    if (s.missing) text += "; " + std::to_string(s.missing) + " deleted from the model";
    s.text = text;
    return s;
}

std::vector<const ON_Geometry*> refsFingerprint(const Node& n, const Document& doc)
{
    std::vector<const ON_Geometry*> now;
    auto mark = [&now](std::uintptr_t v) { now.push_back(reinterpret_cast<const ON_Geometry*>(v)); };
    auto one = [&](const Object& o) {
        now.push_back(o.geometry.get());
        mark(std::uintptr_t(o.layer) * 2654435761u ^ std::hash<std::string>{}(o.name));
    };
    if (refsByQuery(n)) {
        for (const Object* o : referencedObjects(n, doc)) one(*o);
        mark(doc.layers().size());  // a layer renamed may change which objects match
        for (const Layer& l : doc.layers()) mark(std::hash<std::string>{}(l.name));
        return now;
    }
    for (const std::string& u : n.refs) {
        const ON_UUID id = ON_UuidFromString(u.c_str());
        const Object* o = ON_UuidIsNil(id) ? nullptr : doc.findUuid(id);
        if (o) one(*o);
        else now.push_back(nullptr), mark(0);
    }
    return now;
}

}  // namespace dn::nodes

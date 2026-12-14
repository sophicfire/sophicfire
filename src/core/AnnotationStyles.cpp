// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/AnnotationStyles.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

#include "core/Annotation.h"
#include "core/BlockAttributes.h"
#include "core/Dimension.h"
#include "core/Measure.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return static_cast<const char*>(s);
}

}  // namespace

std::string styleName(const ON_DimStyle& s) { return utf8(s.Name()); }

std::vector<std::shared_ptr<const ON_DimStyle>> annotationStyles(const Document& doc)
{
    std::vector<std::shared_ptr<const ON_DimStyle>> out;
    bool own = false;
    for (const auto& s : doc.dimStyles())
        if (s) {
            out.push_back(s);
            own = own || s->Id() == defaultDimStyle().Id();
        }
    if (!own) out.insert(out.begin(), std::make_shared<ON_DimStyle>(defaultDimStyle()));
    return out;
}

std::shared_ptr<const ON_DimStyle> annotationStyleNamed(const Document& doc, const std::string& name)
{
    const std::string want = lower(name);
    for (const auto& s : annotationStyles(doc))
        if (lower(styleName(*s)) == want) return s;
    return nullptr;
}

std::string freeStyleName(const Document& doc, const std::string& base)
{
    if (!annotationStyleNamed(doc, base)) return base;
    for (int n = 2;; ++n) {
        const std::string name = base + " " + std::to_string(n);
        if (!annotationStyleNamed(doc, name)) return name;
    }
}

void putAnnotationStyle(Document& doc, const ON_DimStyle& style)
{
    auto list = annotationStyles(doc);
    bool found = false;
    for (auto& s : list)
        if (s->Id() == style.Id()) {
            s = std::make_shared<ON_DimStyle>(style);
            found = true;
        }
    if (!found) list.push_back(std::make_shared<ON_DimStyle>(style));
    doc.changeDimStyles(std::move(list));
}

ON_UUID duplicateAnnotationStyle(Document& doc, const ON_DimStyle& style)
{
    ON_DimStyle copy(style);
    copy.SetId(ON_CreateId());
    copy.SetIndex(ON_UNSET_INT_INDEX);
    copy.SetParentId(ON_nil_uuid);
    copy.SetName(ON_wString(freeStyleName(doc, styleName(style) + " 2").c_str()));
    // "Name 2" of "Name 2" would be "Name 2 2": the number goes up instead.
    const std::string name = styleName(style);
    if (const size_t sp = name.find_last_of(' '); sp != std::string::npos && sp + 1 < name.size() &&
                                                  std::all_of(name.begin() + long(sp) + 1, name.end(), ::isdigit))
        copy.SetName(ON_wString(freeStyleName(doc, name.substr(0, sp) + " " + std::to_string(std::stoi(name.substr(sp + 1)) + 1)).c_str()));
    putAnnotationStyle(doc, copy);
    return copy.Id();
}

std::vector<ObjectId> annotationsUsingStyle(const Document& doc, const ON_UUID& id)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (const auto* a = ON_Annotation::Cast(o.geometry.get()); a && a->DimensionStyleId() == id) out.push_back(o.id);
    return out;
}

bool deleteAnnotationStyle(Document& doc, const ON_UUID& id)
{
    if (!annotationsUsingStyle(doc, id).empty()) return false;
    auto list = annotationStyles(doc);
    if (list.size() <= 1) return false;
    const auto before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& s) { return s->Id() == id; }), list.end());
    if (list.size() == before) return false;
    doc.changeDimStyles(std::move(list));
    if (doc.currentDimStyleId() == id) doc.setCurrentDimStyle(doc.dimStyles().front()->Id());
    return true;
}

std::vector<ON_DimStyle> readAnnotationStyles(const std::string& path, std::string* error)
{
    std::vector<ON_DimStyle> out;
    ONX_Model model;
    if (!model.Read(path.c_str())) {
        if (error) *error = "The file could not be read as a 3dm file.";
        return out;
    }
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::DimStyle);
    for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent())
        if (const ON_DimStyle* s = ON_DimStyle::Cast(mc); s && !s->IsSystemComponent()) out.push_back(*s);
    if (out.empty() && error) *error = "The file has no annotation styles.";
    return out;
}

int importAnnotationStyles(Document& doc, const std::vector<ON_DimStyle>& styles)
{
    auto list = annotationStyles(doc);
    int n = 0;
    for (const ON_DimStyle& s : styles) {
        ON_DimStyle copy(s);
        copy.SetIndex(ON_UNSET_INT_INDEX);
        copy.SetParentId(ON_nil_uuid);
        const bool idTaken = std::any_of(list.begin(), list.end(), [&](const auto& o) { return o->Id() == copy.Id(); });
        if (idTaken || ON_UuidIsNil(copy.Id())) copy.SetId(ON_CreateId());
        // A free name among the list as it grows.
        std::string name = styleName(copy).empty() ? "Imported" : styleName(copy);
        auto taken = [&](const std::string& nm) {
            return std::any_of(list.begin(), list.end(), [&](const auto& o) { return lower(styleName(*o)) == lower(nm); });
        };
        if (taken(name)) {
            int k = 2;
            while (taken(name + " " + std::to_string(k))) ++k;
            name += " " + std::to_string(k);
        }
        copy.SetName(ON_wString(name.c_str()));
        list.push_back(std::make_shared<ON_DimStyle>(copy));
        ++n;
    }
    if (n) doc.changeDimStyles(std::move(list));
    return n;
}

std::string annotationFontFamily(const Document& doc, const Object& o)
{
    if (const auto* dot = ON_TextDot::Cast(o.geometry.get())) {
        const std::string f = utf8(dot->FontFace());
        return f.empty() ? "Arial" : f;
    }
    if (const auto* a = ON_Annotation::Cast(o.geometry.get())) return utf8(doc.effectiveDimStyle(*a).Font().FamilyName());
    return {};
}

std::vector<std::string> fontsInUse(const Document& doc)
{
    std::set<std::string> fonts;
    for (const Object& o : doc.objects())
        if (const std::string f = annotationFontFamily(doc, o); !f.empty()) fonts.insert(f);
    return {fonts.begin(), fonts.end()};
}

bool hasOwnSettings(const ON_Geometry& g)
{
    const auto* a = ON_Annotation::Cast(&g);
    return a && a->HasDimensionStyleOverrides();
}

// ---------------------------------------------------------------- DimVolume

std::string volumeField(const ON_UUID& object)
{
    char id[64];
    ON_UuidToString(object, id);
    return std::string("%<Volume(\"") + id + "\")>%";
}

bool objectVolume(const ON_Geometry& g, double& volume, ON_3dPoint* centroid)
{
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (!b->IsSolid()) return false;
        volume = std::abs(brepVolume(*b).value);
    } else if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (!b || !b->IsSolid()) return false;
        volume = std::abs(brepVolume(*b).value);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        if (!m->IsClosed()) return false;
        volume = std::abs(meshVolume(*m));
    } else {
        return false;
    }
    if (centroid) *centroid = g.BoundingBox().Center();
    return true;
}

std::string expandTextFields(const Document& doc, const std::string& given,
                             const std::vector<std::pair<std::string, std::string>>* attributes)
{
    const std::string text = expandBlockAttributeFields(given, attributes);
    const std::string open = "%<Volume(\"", close = "\")>%";
    size_t at = text.find(open);
    if (at == std::string::npos) return text;
    // Worked out once per object's geometry (the drawing asks at every frame).
    static std::mutex mu;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::string>> cache;
    std::string out = text;
    while ((at = out.find(open)) != std::string::npos) {
        const size_t end = out.find(close, at + open.size());
        if (end == std::string::npos) break;
        const ON_UUID id = ON_UuidFromString(out.substr(at + open.size(), end - at - open.size()).c_str());
        std::string value = "####";
        if (const Object* o = doc.findUuid(id); o && o->geometry) {
            std::lock_guard<std::mutex> lock(mu);
            auto it = cache.find(o->geometry.get());
            if (it != cache.end() && it->second.first.lock() == o->geometry) value = it->second.second;
            else {
                double v = 0;
                if (objectVolume(*o->geometry, v)) {
                    const char* unit = doc.units() == ON::LengthUnitSystem::Millimeters   ? " mm\xC2\xB3"
                                       : doc.units() == ON::LengthUnitSystem::Centimeters ? " cm\xC2\xB3"
                                       : doc.units() == ON::LengthUnitSystem::Meters      ? " m\xC2\xB3"
                                       : doc.units() == ON::LengthUnitSystem::Inches      ? " in\xC2\xB3"
                                                                                          : "";
                    char buf[64];
                    std::snprintf(buf, sizeof buf, "%.2f%s", v, unit);
                    value = buf;
                }
                for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
                cache[o->geometry.get()] = {o->geometry, value};
            }
        }
        out.replace(at, end + close.size() - at, value);
    }
    return out;
}

}  // namespace dn

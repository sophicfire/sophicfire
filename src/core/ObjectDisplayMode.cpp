// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ObjectDisplayMode.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {
std::string squeezed(const std::string& s)
{
    std::string out;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) out.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// Sketch is DNURBS's own mode: an id of its own, so a file keeps it (other programs pass over an id they do not know).
const ON_UUID kSketchId = ON_UuidFromString("6B3C2F1E-58D4-4C1A-9E2B-D7A1C0F35E81");

struct Entry {
    const char* name;
    const ON_UUID* id;
};
const std::vector<Entry>& entries()
{
    static const std::vector<Entry> all{
        {"Wireframe", &ON_StandardDisplayModeId::Wireframe},   {"Shaded", &ON_StandardDisplayModeId::Shaded},
        {"Rendered", &ON_StandardDisplayModeId::Rendered},     {"Ghosted", &ON_StandardDisplayModeId::Ghosted},
        {"X-Ray", &ON_StandardDisplayModeId::XrayShade},       {"Technical", &ON_StandardDisplayModeId::Technical},
        {"Artistic", &ON_StandardDisplayModeId::Artistic},     {"Pen", &ON_StandardDisplayModeId::Pen},
        {"Monochrome", &ON_StandardDisplayModeId::Monochrome}, {"Arctic", &ON_StandardDisplayModeId::AmbientOcclusion},
        {"Sketch", &kSketchId},
    };
    return all;
}
}  // namespace

const std::vector<std::string>& objectDisplayModeNames()
{
    static const std::vector<std::string> names = [] {
        std::vector<std::string> n;
        for (const Entry& e : entries()) n.push_back(e.name);
        return n;
    }();
    return names;
}

std::string objectDisplayModeNamed(const std::string& typed)
{
    const std::string s = squeezed(typed);
    for (const Entry& e : entries())
        if (squeezed(e.name) == s) return e.name;
    return {};
}

ON_UUID displayModeFileId(const std::string& name)
{
    for (const Entry& e : entries())
        if (name == e.name) return *e.id;
    return ON_nil_uuid;
}

std::string displayModeFromFileId(const ON_UUID& id)
{
    for (const Entry& e : entries())
        if (*e.id == id) return e.name;
    // Rendered with shadows reads as Rendered (DNURBS's shadows are their own switch).
    if (id == ON_StandardDisplayModeId::RenderedShadows) return "Rendered";
    return {};
}

ON_Color renderedFaceColor(const ON_Color& objectColor, const ON_Color& layerColor)
{
    if (objectColor != ON_Color::UnsetColor) return objectColor;
    if (layerColor.Red() == 0 && layerColor.Green() == 0 && layerColor.Blue() == 0) return ON_Color(226, 226, 222);
    return layerColor;
}

}  // namespace dn

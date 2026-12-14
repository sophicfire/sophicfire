// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/LayerNames.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

std::string layerFullName(const Document& doc, int index)
{
    const auto& layers = doc.layers();
    std::string name;
    for (int i = index, guard = 0; i >= 0 && i < int(layers.size()) && guard < 1000; i = layers[size_t(i)].parent, ++guard)
        name = name.empty() ? layers[size_t(i)].name : layers[size_t(i)].name + "::" + name;
    return name;
}

int findLayer(const Document& doc, const std::string& text, std::string* why)
{
    const auto& layers = doc.layers();
    const std::string want = lower(text);
    if (want.empty()) {
        if (why) *why = "Type a layer name or number.";
        return -1;
    }
    for (int i = 0; i < int(layers.size()); ++i)
        if (lower(layerFullName(doc, i)) == want) return i;
    int found = -1, count = 0;
    for (int i = 0; i < int(layers.size()); ++i)
        if (lower(layers[size_t(i)].name) == want) found = i, ++count;
    if (count == 1) return found;
    if (count > 1) {
        if (why) *why = "Several layers are named \"" + text + "\": type the full name (Parent::Child).";
        return -1;
    }
    if (std::all_of(want.begin(), want.end(), [](unsigned char c) { return std::isdigit(c); }) && want.size() < 9) {
        const int n = std::stoi(want);
        if (n >= 1 && n <= int(layers.size())) return n - 1;
    }
    if (why) *why = "No layer \"" + text + "\".";
    return -1;
}

std::string layerListing(const Document& doc)
{
    std::string s = "Layers:";
    for (int i = 0; i < int(doc.layers().size()); ++i) {
        s += (i ? ", " : " ") + std::to_string(i + 1) + " " + layerFullName(doc, i);
        if (i == doc.currentLayer()) s += " *";
    }
    return s;
}

}  // namespace dn

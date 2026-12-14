// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SelectionFilter.h"

#include <cctype>

namespace dn {

const std::vector<FilterKind>& filterKinds()
{
    static const std::vector<FilterKind> kinds = {
        {SelectPoints, "Points"},
        {SelectCurves, "Curves"},
        {SelectSurfaces, "Surfaces"},
        {SelectPolysurfaces, "Polysurfaces"},
        {SelectMeshes, "Meshes"},
        {SelectAnnotations, "Annotations"},
        {SelectLights, "Lights"},
        {SelectBlocks, "Blocks"},
        {SelectControlPoints, "ControlPoints"},
        {SelectSubD, "SubD"},
        {SelectClippingPlanes, "ClippingPlanes"},
        {SelectOthers, "Others"},
        // SubD parts picked with Cmd+Shift (docs/commands/subd_select.md).
        {SelectSubDVertices, "Vertices"},
        {SelectSubDEdges, "Edges"},
        {SelectSubDFaces, "Faces"},
    };
    return kinds;
}

bool filterActive(unsigned filter)
{
    for (const FilterKind& k : filterKinds())
        if (!(filter & k.bit)) return true;
    return false;
}

std::string filterText(unsigned filter)
{
    if (!filterActive(filter)) return "everything";
    // Most kinds on: the few left out are shorter to read.
    size_t off = 0;
    for (const FilterKind& k : filterKinds()) off += !(filter & k.bit);
    if (2 * off <= filterKinds().size()) {
        std::string out;
        for (const FilterKind& k : filterKinds())
            if (!(filter & k.bit)) out += (out.empty() ? "" : ", ") + std::string(k.name);
        return "everything but " + out;
    }
    std::string out;
    for (const FilterKind& k : filterKinds())
        if (filter & k.bit) out += (out.empty() ? "" : ", ") + std::string(k.name);
    return out.empty() ? "nothing" : out;
}

std::string filterOffNames(unsigned filter)
{
    std::string out;
    for (const FilterKind& k : filterKinds())
        if (!(filter & k.bit)) out += (out.empty() ? "" : ",") + std::string(k.name);
    return out;
}

unsigned filterFromOffNames(const std::string& names)
{
    unsigned filter = kFilterAll;
    std::string word;
    auto take = [&] {
        for (const FilterKind& k : filterKinds()) {
            std::string a = k.name;
            bool same = a.size() == word.size();
            for (size_t i = 0; same && i < a.size(); ++i)
                same = std::tolower(static_cast<unsigned char>(a[i])) == std::tolower(static_cast<unsigned char>(word[i]));
            if (same) filter &= ~k.bit;
        }
        word.clear();
    };
    for (char c : names) {
        if (c == ',' || c == ' ') take();
        else word += c;
    }
    take();
    return filter;
}

}  // namespace dn

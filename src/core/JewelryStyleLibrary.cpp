// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66D: the jewelry style library over card 66A's seed (JewelryStyleLibrary.h).
#include "core/JewelryStyleLibrary.h"

#include <algorithm>
#include <set>

#include "core/JewelryFit.h"
#include "core/JewelryStyle.h"

namespace dn::jewelry {

namespace {

struct EntryText {
    const char* name;
    const char* text;
};
const EntryText kTexts[] = {
#include "core/JewelryStyleLibraryData.inc"
};

}  // namespace

const dn::style::Library& styleLibrary()
{
    static const dn::style::Library L([] {
        // Card 66A's spec (its schema, its entries, how the library is named) with this card's entries added.
        // (The seed's spec keeps no texts once read: its schema and entries are taken again from it.)
        dn::style::LibrarySpec s = library().spec();
        s.texts.clear();
        s.texts.push_back({"schema", dn::json::write(library().schema())});
        for (const std::string& id : library().libraryIds()) s.texts.push_back({id, library().libraryText(id)});
        for (const EntryText& t : kTexts) s.texts.push_back({t.name, t.text});
        fit::registerMeasures();
        return s;
    }());
    return L;
}

std::vector<std::string> styleIds() { return styleLibrary().libraryIds(); }

bool isSeedEntry(const std::string& id) { return library().written(id) != nullptr; }

std::vector<std::string> styleGroups()
{
    std::vector<std::string> out;
    for (const std::string& id : styleIds())
        if (const dn::json::Value* w = styleLibrary().written(id))
            if (const dn::json::Value* a = w->get("about"))
                if (const std::string g = a->str("group"); !g.empty() && std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
    static const std::vector<std::string> order = {"ring-types", "other-types", "periods", "modern", "designers", "techniques", "china", "world"};
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return std::find(order.begin(), order.end(), a) - order.begin() < std::find(order.begin(), order.end(), b) - order.begin();
    });
    return out;
}

std::vector<std::string> styleGroupMembers(const std::string& group)
{
    std::vector<std::string> out;
    for (const std::string& id : styleIds())
        if (const dn::json::Value* w = styleLibrary().written(id))
            if (const dn::json::Value* a = w->get("about"); a && a->str("group") == group) out.push_back(id);
    return out;
}

}  // namespace dn::jewelry

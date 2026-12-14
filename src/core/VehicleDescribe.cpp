// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: a vehicle category or form language in words (Vehicle.h describeText, listText), shared by the Vehicle
// command (List, Describe=), MCP's describe_style kind=vehicle and the Vehicle window.
#include <cstdio>
#include <string>

#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"

namespace dn::vehicle {

namespace {

std::string fmt(double v, int d = 3)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot) break;
    }
    return s;
}

}  // namespace

std::string describeText(const std::string& name)
{
    const std::string id = idOf(name);
    if (id.empty()) {
        if (const std::string lid = languageOf(name); !lid.empty()) return languageText(lid);
        return {};
    }
    Json e;
    std::string why;
    if (!library().resolve(id, e, why)) return {};
    const Json* a = e.get("about");
    std::string said = a ? a->str("name") + " (" + a->str("name_zh") + ", " + a->str("family") + "): " + a->str("summary") : id;
    if (a) {
        said += "\n  test size: " + a->str("test");
        if (const Json* d = a->get("differs_from"))
            for (const Json& x : d->items) said += "\n  " + x.s;
    }
    if (const Json* pk = e.get("package")) {
        said += "\n  package (metres, degrees):";
        for (const auto& [k, v] : pk->fields)
            if (v.isNumber()) said += " " + k + "=" + fmt(v.n);
    }
    if (const Json* r = e.get("rules")) {
        said += "\n  rules:";
        for (const auto& [k, v] : r->fields) said += " " + k + "=" + (v.isNumber() ? fmt(v.n) : v.s);
    }
    if (const Json* r = e.get("recognition"))
        if (const Json* c = r->get("criteria"))
            for (const Json& x : c->items) said += "\n  criterion " + x.str("measure") + ": " + x.str("what");
    // The languages that shape it.
    std::string langs;
    for (const std::string& l : languageIds())
        for (const auto& c : languageApplies(l))
            if (c == id) langs += (langs.empty() ? "" : ", ") + l;
    if (!langs.empty()) said += "\n  form languages that shape it (Language=): " + langs;
    return said;
}

std::string listText()
{
    std::string said = "Vehicle categories (Vehicle Type=ID [Wheelbase= Length= Person= ...]; Describe=ID for one):";
    for (const std::string& f : families()) {
        said += "\n  " + f + ":";
        for (const std::string& id : idsOfFamily(f)) {
            Json e;
            std::string why;
            if (!library().resolve(id, e, why)) continue;
            const Json* a = e.get("about");
            said += "\n    " + id + " - " + (a ? a->str("name") + " " + a->str("name_zh") + ": " + a->str("summary") + " Test size: " + a->str("test") : std::string());
        }
    }
    said += "\nForm languages (Vehicle Type=ID Language=ID; VehicleStyle Language=ID):\n" + languagesListText();
    return said;
}

}  // namespace dn::vehicle

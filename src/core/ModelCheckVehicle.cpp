// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A (docs/commands/batch67_vehicles.md "67A"): check vehicle_package and style_fit kind=vehicle on a document's
// objects: each vehicle package among them (the parts Vehicle made share a package id) read back as it is now
// (core/Vehicle.h fromDocument) and checked, one row an item, each with its number, its limit and the package's first
// object id.
#include <set>

#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/Vehicle.h"
#include "core/VehicleAnatomy.h"

namespace dn {

namespace {

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

std::vector<std::pair<ObjectId, std::vector<const Object*>>> vehiclePackagesAmong(const Document& doc, const std::vector<const Object*>& objs)
{
    std::vector<std::pair<ObjectId, std::vector<const Object*>>> out;
    std::set<std::string> seen;
    for (const Object* o : objs) {
        if (!o) continue;
        const std::string id = userText(*o, vehicle::kIdKey);
        if (id.empty() || !seen.insert(id).second) continue;
        ObjectId first = 0;
        std::vector<const Object*> parts;
        for (const Object& x : doc.objects())
            if (userText(x, vehicle::kIdKey) == id) {
                parts.push_back(&x);
                if (!first || x.id < first) first = x.id;
            }
        out.push_back({first, parts});
    }
    return out;
}

std::vector<CheckRow> vehicleChecks(const Document& doc, const CheckRequest&, const std::vector<const Object*>& objs, std::string& error, int which)
{
    std::vector<CheckRow> rows;
    const auto packages = vehiclePackagesAmong(doc, objs);
    const bool surface = which == 1, anatomy = which == 2;
    const std::string name = anatomy ? "vehicle_anatomy" : surface ? "vehicle_surface" : "vehicle_package";
    if (packages.empty()) {
        error = name + ": none of the objects is part of a vehicle package (make one with Vehicle Type=sedan)";
        return rows;
    }
    const double upm = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    for (const auto& [first, parts] : packages) {
        vehicle::Package pk;
        vehicle::Place place;
        std::string why;
        if (!vehicle::fromDocument(doc, parts, pk, place, why)) {
            error = name + ": " + why + ".";
            return rows;
        }
        int fails = 0;
        const auto items = anatomy ? vehicle::checkAnatomy(pk) : surface ? vehicle::checkSurface(pk) : vehicle::check(pk);
        for (const auto& it : items) {
            Info x = Info::mapOf();
            x.set("check", Info::of(name));
            x.set("id", Info::of(double(first)));
            x.set("vehicle", Info::of(pk.category));
            x.set("item", Info::of(it.item));
            x.set("level", Info::of(it.level));
            // Lengths in the model's units (the package works in metres).
            const bool metres = it.unit == " m";
            if (it.hasValue) x.set("value", Info::of(metres ? it.value * upm : it.value));
            if (it.hasLimit) x.set("limit", Info::of(metres ? it.limit * upm : it.limit));
            if (!it.unit.empty()) x.set("unit", Info::of(metres ? std::string("model units (metres x ") + std::to_string(upm) + ")" : it.unit.substr(it.unit[0] == ' ' ? 1 : 0)));
            x.set("summary", Info::of(it.text));
            if (it.level == "fail") ++fails;
            rows.push_back({std::move(x), it.level != "fail", name + " " + pk.category + " " + it.item + ": " + it.text});
        }
        Info all = Info::mapOf();
        all.set("check", Info::of(name));
        all.set("id", Info::of(double(first)));
        all.set("vehicle", Info::of(pk.category));
        all.set("item", Info::of(anatomy ? "anatomy" : surface ? "surface" : "package"));
        all.set("fails", Info::of(double(fails)));
        all.set("summary", Info::of(pk.name + ": " + (fails ? std::to_string(fails) + " of " + std::to_string(items.size()) + " items fail" : "every item passes")));
        rows.push_back({std::move(all), fails == 0, name + " " + pk.category + ": " + std::to_string(fails) + " items fail"});
    }
    return rows;
}

std::vector<std::pair<ObjectId, dn::form::FitResult>> vehicleFits(const Document& doc, const std::vector<const Object*>& objs, const dn::json::Value& style)
{
    std::vector<std::pair<ObjectId, dn::form::FitResult>> out;
    for (const auto& [first, parts] : vehiclePackagesAmong(doc, objs)) {
        vehicle::Package pk;
        vehicle::Place place;
        std::string why;
        if (!vehicle::fromDocument(doc, parts, pk, place, why)) {
            dn::form::FitResult f;
            f.style = style.str("id", "own");
            f.error = why;
            out.push_back({first, f});
            continue;
        }
        out.push_back({first, vehicle::fit(pk, style)});
    }
    return out;
}

}  // namespace dn

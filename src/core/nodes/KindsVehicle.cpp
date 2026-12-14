// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A (docs/commands/batch67_vehicles.md "67A"): vehicles as nodes, category "Vehicle" (交通工具). The package of a
// category (Vehicle's builder, core/Vehicle.h) with each group of parts its own output, so a slider on Main drags the
// wheelbase (or the length) and the overhangs, cabin, span or beam follow by the category's rules; the check and the
// criteria come out as text. Lengths in the model's units (card 46A: Metre=1 types metres); geometry in the model's unit.
//
//   vehicle.package   Type, Main, Person, Values, Plane, Language (card 67D: a form language), Metre -> Ground, Wheels,
//                     People, Power, Luggage, Body, Glass, Lift, All, Length, Check, Fit (the language's criteria too)
// Card 67C: one node a part kind (core/VehicleParts.h), group Parts: vehicle.wheel, vehicle.lamp, vehicle.grille,
// vehicle.mirror, vehicle.handle, vehicle.wiper, vehicle.glass, vehicle.rotor, vehicle.propeller, vehicle.nacelle,
// vehicle.gear, vehicle.windows, vehicle.portholes, vehicle.mast, vehicle.sail, vehicle.rail.
//   Body, Face, Along, Up, Out, Plane, [Shape], the kind's values, Metre -> Part, On Face, Faces
// On a body: placed on its face by name (Along / Up -1..1 across the face); without one: at Plane (x across, y up, z out).
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>

#include "core/Tr.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleParts.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace vh = dn::vehicle;
using Json = vh::Json;
constexpr const char* kCat = "Vehicle";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Vehicle"),  QT_TRANSLATE_NOOP("DNURBS", "Vehicle Package"), QT_TRANSLATE_NOOP("DNURBS", "Main"),
    QT_TRANSLATE_NOOP("DNURBS", "Person"),   QT_TRANSLATE_NOOP("DNURBS", "Ground"),          QT_TRANSLATE_NOOP("DNURBS", "Wheels"),
    QT_TRANSLATE_NOOP("DNURBS", "People"),   QT_TRANSLATE_NOOP("DNURBS", "Power"),           QT_TRANSLATE_NOOP("DNURBS", "Luggage"),
    QT_TRANSLATE_NOOP("DNURBS", "Glass"),    QT_TRANSLATE_NOOP("DNURBS", "Lift"),            QT_TRANSLATE_NOOP("DNURBS", "Check"),
    QT_TRANSLATE_NOOP("DNURBS", "Packages"),
    // Card 67C: the part nodes' names and ports.
    QT_TRANSLATE_NOOP("DNURBS", "Parts"),
    QT_TRANSLATE_NOOP("DNURBS", "Body"),
    QT_TRANSLATE_NOOP("DNURBS", "Face"),
    QT_TRANSLATE_NOOP("DNURBS", "Along"),
    QT_TRANSLATE_NOOP("DNURBS", "Up"),
    QT_TRANSLATE_NOOP("DNURBS", "Out"),
    QT_TRANSLATE_NOOP("DNURBS", "Shape"),
    QT_TRANSLATE_NOOP("DNURBS", "Part"),
    QT_TRANSLATE_NOOP("DNURBS", "On Face"),
    QT_TRANSLATE_NOOP("DNURBS", "Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Wheel"),
    QT_TRANSLATE_NOOP("DNURBS", "Lamp cluster"),
    QT_TRANSLATE_NOOP("DNURBS", "Intake / grille"),
    QT_TRANSLATE_NOOP("DNURBS", "Mirror"),
    QT_TRANSLATE_NOOP("DNURBS", "Door handle"),
    QT_TRANSLATE_NOOP("DNURBS", "Wiper"),
    QT_TRANSLATE_NOOP("DNURBS", "Curved glass"),
    QT_TRANSLATE_NOOP("DNURBS", "Rotor"),
    QT_TRANSLATE_NOOP("DNURBS", "Propeller"),
    QT_TRANSLATE_NOOP("DNURBS", "Engine nacelle"),
    QT_TRANSLATE_NOOP("DNURBS", "Landing gear"),
    QT_TRANSLATE_NOOP("DNURBS", "Window row"),
    QT_TRANSLATE_NOOP("DNURBS", "Portholes"),
    QT_TRANSLATE_NOOP("DNURBS", "Mast"),
    QT_TRANSLATE_NOOP("DNURBS", "Sail"),
    QT_TRANSLATE_NOOP("DNURBS", "Rail"),
    QT_TRANSLATE_NOOP("DNURBS", "Diameter"),
    QT_TRANSLATE_NOOP("DNURBS", "Width"),
    QT_TRANSLATE_NOOP("DNURBS", "Aspect"),
    QT_TRANSLATE_NOOP("DNURBS", "Spokes"),
    QT_TRANSLATE_NOOP("DNURBS", "Brake"),
    QT_TRANSLATE_NOOP("DNURBS", "Dish"),
    QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Depth"),
    QT_TRANSLATE_NOOP("DNURBS", "Cells"),
    QT_TRANSLATE_NOOP("DNURBS", "Bars"),
    QT_TRANSLATE_NOOP("DNURBS", "Frame"),
    QT_TRANSLATE_NOOP("DNURBS", "Taper"),
    QT_TRANSLATE_NOOP("DNURBS", "Stalk"),
    QT_TRANSLATE_NOOP("DNURBS", "Length"),
    QT_TRANSLATE_NOOP("DNURBS", "Arm"),
    QT_TRANSLATE_NOOP("DNURBS", "Angle"),
    QT_TRANSLATE_NOOP("DNURBS", "Inset"),
    QT_TRANSLATE_NOOP("DNURBS", "Offset"),
    QT_TRANSLATE_NOOP("DNURBS", "Bow"),
    QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Blades"),
    QT_TRANSLATE_NOOP("DNURBS", "Chord"),
    QT_TRANSLATE_NOOP("DNURBS", "Pitch"),
    QT_TRANSLATE_NOOP("DNURBS", "Twist"),
    QT_TRANSLATE_NOOP("DNURBS", "Hub"),
    QT_TRANSLATE_NOOP("DNURBS", "Phase"),
    QT_TRANSLATE_NOOP("DNURBS", "Pylon"),
    QT_TRANSLATE_NOOP("DNURBS", "Intake"),
    QT_TRANSLATE_NOOP("DNURBS", "Nozzle"),
    QT_TRANSLATE_NOOP("DNURBS", "Leg"),
    QT_TRANSLATE_NOOP("DNURBS", "Wheel Width"),
    QT_TRANSLATE_NOOP("DNURBS", "Wheels"),
    QT_TRANSLATE_NOOP("DNURBS", "Strut"),
    QT_TRANSLATE_NOOP("DNURBS", "Count"),
    QT_TRANSLATE_NOOP("DNURBS", "Rim"),
    QT_TRANSLATE_NOOP("DNURBS", "Spreaders"),
    QT_TRANSLATE_NOOP("DNURBS", "Spread"),
    QT_TRANSLATE_NOOP("DNURBS", "Boom"),
    QT_TRANSLATE_NOOP("DNURBS", "Boom Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Luff"),
    QT_TRANSLATE_NOOP("DNURBS", "Foot"),
    QT_TRANSLATE_NOOP("DNURBS", "Rake"),
    QT_TRANSLATE_NOOP("DNURBS", "Camber"),
    QT_TRANSLATE_NOOP("DNURBS", "Spacing"),
    QT_TRANSLATE_NOOP("DNURBS", "Post"),
};

// Which output a part goes to (card 67B: the body's shells are the Body, its wing and tail shells the Lift, its glass
// patches the Glass, its panel lines the Body).
int groupOf(const std::string& role, const std::string& name = {})
{
    if (role == "shell" && (name.rfind("wing", 0) == 0 || name.rfind("tailplane", 0) == 0 || name == "fin")) return 7;
    if (role == "window") return 6;
    if (role == "ground" || role == "waterline") return 0;
    if (role == "wheel" || role == "well" || role == "gear") return 1;
    if (role == "person") return 2;
    if (role == "power" || role == "engine") return 3;
    if (role == "luggage") return 4;
    if (role == "glass" || role == "pane") return 6;
    if (role == "wing" || role == "htail" || role == "vtail" || role == "rotor" || role == "sail" || role == "keel" || role == "mast") return 7;
    return 5;  // body, fuselage, hull, house
}

NodeKind packageKind()
{
    NodeKind k = kind("vehicle.package", "Vehicle Package", kCat);
    k.group = "Packages";
    k.inputs = {in("Type", Type::Text, text("sedan")), in("Main", Type::Number, num(-1)), in("Person", Type::Number, num(-1)),
                in("Values", Type::Text, text("")),    in("Plane", Type::Plane, plane(ON_Plane::World_xy)),
                in("Language", Type::Text, text(""))};  // card 67D: a form language (empty: none)
    k.inputs[0].choices = [] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const std::string& id : vh::ids()) out.push_back({id, id});
        return out;
    };
    k.inputs[5].choices = [] {
        std::vector<std::pair<std::string, std::string>> out = {{"", "none"}};
        for (const std::string& id : vh::languageIds()) out.push_back({id, id});
        return out;
    };
    k.outputs = {out("Ground", Type::Geometry), out("Wheels", Type::Geometry), out("People", Type::Geometry), out("Power", Type::Geometry),
                 out("Luggage", Type::Geometry), out("Body", Type::Geometry),  out("Glass", Type::Geometry),  out("Lift", Type::Geometry),
                 out("All", Type::Geometry),     out("Length", Type::Number),  out("Check", Type::Text),      out("Fit", Type::Text)};
    for (size_t i = 0; i < 9; ++i) k.outputs[i].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const Lengths& L = lengths();
        const double toMetres = 1 / (L.model > 0 ? L.model : 1);
        vh::Params p;
        p.category = vh::idOf(words(a.in[0]));
        if (p.category.empty()) return error = tr("Type: no such vehicle category (Vehicle List names them)."), false;
        Json e;
        std::string why;
        if (!vh::library().resolve(p.category, e, why)) return error = why, false;
        const std::string main = e.get("rules") ? e.get("rules")->str("main", "wheelbase") : std::string("wheelbase");
        if (const double m = number(a.in[1]); m > 0) p.values[main] = m * toMetres;
        if (const double s = number(a.in[2]); s > 0) p.person = s * toMetres;
        // Values: "Track=1600 WheelD=700" (lengths in the model's units, angles in degrees).
        {
            const std::string v = words(a.in[3]);
            size_t s = 0;
            while (s < v.size()) {
                while (s < v.size() && (v[s] == ' ' || v[s] == ',' || v[s] == ';')) ++s;
                size_t t = s;
                while (t < v.size() && v[t] != ' ' && v[t] != ',' && v[t] != ';') ++t;
                const std::string w = v.substr(s, t - s);
                s = t;
                const size_t eq = w.find('=');
                if (eq == std::string::npos || eq == 0) continue;
                const std::string f = vh::fieldOf(w.substr(0, eq));
                if (f.empty()) return error = tr("Values: no package value \"%1\".", w.substr(0, eq)), false;
                const double x = std::atof(w.substr(eq + 1).c_str()) * (vh::isLength(f) ? L.typed : 1);
                p.values[f] = vh::isLength(f) ? x * toMetres : x;
            }
        }
        if (a.in.size() > 5) p.language = words(a.in[5]);
        vh::Package pk;
        if (!vh::build(p, pk, why)) return error = why, false;
        vh::Place place;
        place.frame = planeOf(a.in[4]);
        place.unitsPerMetre = L.model;
        const ON_Xform xf = place.xform();
        for (const vh::Part& part : pk.parts) {
            // Card 67B: the envelopes a body replaces (hidden in the model) and the body's cage are left out.
            if (!part.geometry || part.hidden || part.role == "cage") continue;
            std::unique_ptr<ON_Geometry> g(part.geometry->Duplicate());
            g->Transform(xf);
            Value v = geometry(std::move(g));
            a.out[size_t(groupOf(part.role, part.name))].push_back(v);
            a.out[8].push_back(v);
        }
        a.out[9].push_back(Value::number(pk.n("length") * L.model));
        a.out[10].push_back(Value::text(vh::checkText(vh::check(pk))));
        a.out[11].push_back(Value::text(vh::fit(pk, e).text() + (pk.language.empty() ? std::string() : "\n" + vh::fitId(pk, pk.language).text())));
        for (const auto& n : pk.notes) a.warnings.push_back(n);
        return true;
    };
    withLengths(k, {LengthMode::Model, {{"Main"}, {"Person"}}});
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A vehicle category's package (Vehicle): Type (sedan, hatchback, fastback, suv, sports-car, pickup, van, convertible, bicycle, motorcycle, truck, bus, tram, locomotive, airliner, business-jet, light-aircraft, glider, helicopter, drone, sailboat, speedboat, yacht, cargo-ship), Main the wheelbase (cars, two-wheelers, heavy) or the length (aircraft, boats; -1: the category's test size) with the overhangs, cabin, span or beam following the category's rules, Person a stature (-1: 1.75 m), Values any package value (\"Track=1600 WheelD=700\"). Each group of parts is its own output; Check is check vehicle_package, Fit the category's criteria"));
    return k;
}


// A value's port name: "wheel_width" -> "Wheel Width".
std::string portName(const std::string& key)
{
    std::string o;
    bool up = true;
    for (char c : key) {
        if (c == '_') {
            o += ' ';
            up = true;
            continue;
        }
        o += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
        up = false;
    }
    return o;
}

NodeKind partNode(const vh::PartKind& pk)
{
    NodeKind k = kind(("vehicle." + pk.id).c_str(), pk.name.c_str(), kCat);
    k.group = "Parts";
    k.inputs = {maybe(in("Body", Type::Geometry)), in("Face", Type::Text, text(pk.face.c_str())), in("Along", Type::Number, num(0)),
                in("Up", Type::Number, num(0)),     in("Out", Type::Number, num(0)),               in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    if (!pk.shapes.empty()) {
        k.inputs.push_back(in("Shape", Type::Text, text(pk.shapes.front().c_str())));
        const auto shapes = pk.shapes;
        k.inputs.back().choices = [shapes] {
            std::vector<std::pair<std::string, std::string>> out;
            for (const std::string& s : shapes) out.push_back({s, s});
            return out;
        };
    }
    LengthSpec ls;
    ls.mode = LengthMode::WorkInMetres;
    ls.inputs.push_back({"Out"});
    static std::deque<std::string> names;  // the port names the length rules point at (kept for the program's life)
    for (const vh::PartValue& v : pk.values) {
        names.push_back(portName(v.key));
        k.inputs.push_back(in(names.back().c_str(), Type::Number, num(v.def)));
        if (v.length) ls.inputs.push_back({names.back().c_str(), v.def, 1, 0, v.hi * 1.001});
    }
    k.outputs = {out("Part", Type::Geometry), out("On Face", Type::Text), out("Faces", Type::Text)};
    const std::string id = pk.id;
    const bool hasShape = !pk.shapes.empty();
    k.run = [id, hasShape](RunArgs& a, std::string& error) {
        const vh::PartKind* pk = vh::partKind(id);
        if (!pk) return error = "no part kind " + id, false;
        vh::PartSpec spec;
        spec.kind = id;
        size_t at = 6;
        if (hasShape) spec.shape = words(a.in[at++]);
        for (const vh::PartValue& v : pk->values) spec.v[v.key] = number(a.in[at++]);
        std::string why;
        std::unique_ptr<ON_Brep> part;
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* body = a.in[0].empty() ? nullptr : brepOf(a.in[0], keep);
        if (!a.in[0].empty() && !body) return error = tr("Body: give a polysurface (a vehicle's body, a fuselage, a hull)."), false;
        if (body) {
            vh::Spot spot;
            spot.face = words(a.in[1]);
            spot.along = number(a.in[2]);
            spot.up = number(a.in[3]);
            spot.out = number(a.in[4]);
            vh::FaceFrame ff;
            if (!vh::faceFrame(*body, nullptr, spot, ff, why)) return error = why, false;
            part = vh::makePartOn(spec, *body, nullptr, spot, why);
            a.out[1].push_back(Value::text(ff.name));
            std::string all;
            for (const std::string& n : vh::faceNamesOf(*body, nullptr)) all += (all.empty() ? "" : " ") + n;
            a.out[2].push_back(Value::text(all));
        } else {
            if (pk->fromFace) return error = tr("Body: a %1 takes its shape from a face; give it a body.", id), false;
            ON_Plane pl = planeOf(a.in[5]);
            pl.origin = pl.origin + pl.zaxis * number(a.in[4]);
            part = vh::makePart(spec, pl, why);
        }
        if (!part) return error = why, false;
        a.out[0].push_back(geometry(std::move(part)));
        return true;
    };
    withLengths(k, ls);
    std::string d = pk.what + ". On a body: placed on its face by name (Face; Along and Up from -1 to 1 across the face, Out off it); without one, at Plane (x across, y up, z out).";
    if (hasShape) {
        d += " Shape:";
        for (const std::string& s : pk.shapes) d += " " + s;
        d += ".";
    }
    for (const vh::PartValue& v : pk.values) d += " " + portName(v.key) + ": " + v.what + ".";
    static std::deque<std::string> descriptions;
    descriptions.push_back(d);
    addKindDescription(k.key, descriptions.back().c_str());
    return k;
}

std::vector<NodeKind> allKinds()
{
    std::vector<NodeKind> out{packageKind()};
    for (const vh::PartKind& pk : vh::partKinds()) out.push_back(partNode(pk));
    return out;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return allKinds(); });


}  // namespace
}  // namespace dn::nodes::kindlib

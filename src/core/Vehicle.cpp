// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A: the vehicle library, the numbers a package is built from (its rules), where it sits in a model and reading
// it back from a document (Vehicle.h). The geometry is VehicleBuild.cpp; the measures and the check VehicleMeasure.cpp.
#include "core/Vehicle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

#include "core/Document.h"

namespace dn::vehicle {

const char* const kIdKey = "Vehicle.Id";
const char* const kRoleKey = "Vehicle.Role";
const char* const kPartKey = "Vehicle.Part";
const char* const kParamsKey = "Vehicle.Params";
const char* const kPlaceKey = "Vehicle.Place";
const char* const kPeopleKey = "Vehicle.People";

namespace {

struct EntryText {
    const char* name;
    const char* text;
};
const EntryText kTexts[] = {
#include "core/VehiclesData.inc"
};

const dn::style::Library& lib()
{
    static const dn::style::Library L([] {
        dn::style::LibrarySpec s;
        s.kind = "vehicle";
        s.thing = "vehicle category";
        s.things = "vehicle categories";
        s.layers = {{"about", "说明"}, {"package", "尺寸包和骨架"}, {"rules", "跟随规则"}, {"recognition", "判据"}};
        for (const EntryText& t : kTexts) s.texts.push_back({t.name, t.text});
        s.peopleFields = {"references"};
        s.schemaHint = "Vehicle Describe=schema";
        s.userFolder = "vehicles";
        s.layerNotSet = " not set";
        s.defaultId = "sedan";
        return s;
    }());
    return L;
}

[[maybe_unused]] const bool kRegistered = (dn::style::registerLibrary("vehicle", &library), true);

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string squash(const std::string& s)
{
    std::string o;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) o += char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

const char* const kFamilies[] = {"car", "two-wheeler", "heavy", "aircraft", "boat"};

}  // namespace

const dn::style::Library& library() { return lib(); }

// Card 67D: the library holds the form languages too (about.family "language", VehicleLanguage.h); the categories are
// the rest.
bool isLanguageEntry(const std::string& id)
{
    const Json* w = lib().written(id);
    const Json* a = w ? w->get("about") : nullptr;
    return a && a->str("family") == "language";
}

std::vector<std::string> ids()
{
    std::vector<std::string> out;
    for (const std::string& id : lib().libraryIds())
        if (!isLanguageEntry(id)) out.push_back(id);
    return out;
}

std::vector<std::string> families() { return {std::begin(kFamilies), std::end(kFamilies)}; }

std::vector<std::string> idsOfFamily(const std::string& family)
{
    std::vector<std::string> out;
    for (const std::string& id : ids())
        if (const Json* w = lib().written(id))
            if (const Json* a = w->get("about"); a && a->str("family") == family) out.push_back(id);
    return out;
}

std::vector<std::string> groups()
{
    std::vector<std::string> out;
    for (const std::string& f : families())
        for (const std::string& id : idsOfFamily(f))
            if (const Json* a = lib().written(id)->get("about")) {
                const std::string g = a->str("group");
                if (!g.empty() && std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
            }
    return out;
}

std::vector<std::string> groupMembers(const std::string& group)
{
    std::vector<std::string> out;
    for (const std::string& f : families())
        for (const std::string& id : idsOfFamily(f))
            if (const Json* a = lib().written(id)->get("about"); a && a->str("group") == group) out.push_back(id);
    return out;
}

std::string idOf(const std::string& name)
{
    const std::string id = lib().idByName(name);
    return isLanguageEntry(id) ? std::string() : id;
}

const std::vector<std::string>& numberFields()
{
    static const std::vector<std::string> f = [] {
        std::vector<std::string> out;
        const Json* layers = lib().schema().get("layers");
        const Json* pk = layers ? layers->get("package") : nullptr;
        if (pk)
            for (const auto& [k, v] : pk->fields)
                if (v.isObject() && v.str("type") == "number") out.push_back(k);
        return out;
    }();
    return f;
}

std::string fieldOf(const std::string& word)
{
    const std::string w = squash(word);
    if (w.empty()) return {};
    for (const std::string& f : numberFields())
        if (squash(f) == w) return f;
    // A few words people say.
    static const std::map<std::string, std::string> said = {{"wheeldiameter", "wheel_d"}, {"wheel", "wheel_d"}, {"tyre", "wheel_d"},
                                                             {"tire", "wheel_d"}, {"tyrewidth", "wheel_w"}, {"tirewidth", "wheel_w"},
                                                             {"frontoverhang", "front_overhang"}, {"fo", "front_overhang"},
                                                             {"rearoverhang", "rear_overhang"}, {"ro", "rear_overhang"}, {"clearance", "ground_clearance"},
                                                             {"hpoint", "h_point"}, {"beam", "width"}, {"loa", "length"}, {"gauge", "track"},
                                                             {"steer", "max_steer"}, {"wingspan", "span"}, {"fuselage", "fuselage_d"}};
    if (auto it = said.find(w); it != said.end()) return it->second;
    return {};
}

bool isLength(const std::string& field)
{
    static const std::set<std::string> notLength = {"back_angle", "sweep", "dihedral", "tail_sweep", "deadrise", "max_steer", "axles", "axles_per_bogie",
                                                    "rows", "standing", "engines", "rotors", "abreast", "decks", "wing_x", "wing_z", "htail_z", "bow_share",
                                                    "body", "gap_cut",
                                                    // card 67D: shares, counts and switches
                                                    "tail_cut", "tail_taper", "strakes", "facet", "glass_wrap", "spats", "nose_blunt", "stem_rake",
                                                    "sheer_spring", "planks",
                                                    // card 67E
                                                    "wedge_line", "arc_roof", "strake_long", "strake_share",
                                                    // card 67F
                                                    "pillar_black"};
    return !notLength.count(field);
}

Json paramsJson(const Params& p)
{
    Json j = Json::object();
    j.set("category", Json::string(p.category));
    j.set("person", Json::number(p.person));
    Json v = Json::object();
    for (const auto& [k, x] : p.values) v.set(k, Json::number(x));
    j.set("values", v);
    if (p.detail != "full") j.set("detail", Json::string(p.detail));
    if (!p.partValues.empty()) {
        Json pv = Json::object();
        for (const auto& [k, x] : p.partValues) pv.set(k, Json::number(x));
        j.set("parts", pv);
    }
    if (!p.language.empty()) j.set("language", Json::string(p.language));
    return j;
}

bool paramsFromJson(const Json& j, Params& out)
{
    if (!j.isObject() || j.str("category").empty()) return false;
    out = Params();
    out.category = j.str("category");
    out.person = j.num("person", 1.75);
    if (const Json* v = j.get("values"))
        for (const auto& [k, x] : v->fields)
            if (x.isNumber()) out.values[k] = x.n;
    out.detail = j.str("detail", "full");
    if (const Json* v = j.get("parts"))
        for (const auto& [k, x] : v->fields)
            if (x.isNumber()) out.partValues[k] = x.n;
    out.language = j.str("language");
    return true;
}

std::string paramsText(const Params& p)
{
    std::string s = "Type=" + p.category;
    char buf[64];
    for (const auto& [k, v] : p.values) {
        std::snprintf(buf, sizeof buf, " %s=%.4g", k.c_str(), v);
        s += buf;
    }
    if (std::fabs(p.person - 1.75) > 1e-9) {
        std::snprintf(buf, sizeof buf, " Person=%.4g", p.person);
        s += buf;
    }
    if (p.detail != "full") s += " Parts=" + p.detail;
    for (const auto& [k, v] : p.partValues) {
        std::snprintf(buf, sizeof buf, " %s=%.4g", k.c_str(), v);
        s += buf;
    }
    if (!p.language.empty()) s += " Language=" + p.language;
    return s;
}

// ---------------------------------------------------------------- the numbers and the rules

bool resolveNumbers(const Json& entry, const Params& p, std::map<std::string, double>& num, std::vector<std::string>& notes, std::string& why)
{
    num.clear();
    const Json* pk = entry.get("package");
    if (!pk) return why = "the category has no package layer", false;
    for (const auto& [k, v] : pk->fields)
        if (v.isNumber()) num[k] = v.n;
    for (const auto& [k, v] : p.values)
        if (std::find(numberFields().begin(), numberFields().end(), k) == numberFields().end())
            return why = "no package value \"" + k + "\" (Vehicle Describe=" + entry.str("id") + " lists them)", false;
    const Json* rules = entry.get("rules");
    auto rule = [&](const char* k, double fb) { return rules ? rules->num(k, fb) : fb; };
    const std::string main = rules ? rules->str("main", "wheelbase") : std::string("wheelbase");
    auto given = [&](const char* k) { return p.values.count(k) > 0; };
    char buf[200];
    if (main == "wheelbase") {
        const double wb0 = num["wheelbase"], fo0 = num["front_overhang"], ro0 = num["rear_overhang"];
        const double f = rule("front_follows", 0.1), r = rule("rear_follows", 0.2), g = rule("glass_follows", 0.5);
        double delta = 0;
        if (given("wheelbase")) {
            delta = p.values.at("wheelbase") - wb0;
        } else if (given("length")) {
            // The length asked for: the wheelbase and the overhangs that follow it share the change.
            const double L0 = fo0 + wb0 + ro0;
            double k = 1 + (given("front_overhang") ? 0 : f) + (given("rear_overhang") ? 0 : r);
            double fixed = (given("front_overhang") ? p.values.at("front_overhang") - fo0 : 0) + (given("rear_overhang") ? p.values.at("rear_overhang") - ro0 : 0);
            delta = (p.values.at("length") - L0 - fixed) / k;
        }
        num["wheelbase"] = wb0 + delta;
        if (std::fabs(delta) > 1e-9) {
            if (!given("front_overhang")) {
                num["front_overhang"] = std::max(rule("min_front", 0), fo0 + f * delta);
                std::snprintf(buf, sizeof buf, "front overhang %.3f -> %.3f m: takes %.0f %% of the wheelbase's change", fo0, num["front_overhang"], f * 100);
                notes.push_back(buf);
            }
            if (!given("rear_overhang")) {
                num["rear_overhang"] = std::max(rule("min_rear", 0), ro0 + r * delta);
                std::snprintf(buf, sizeof buf, "rear overhang %.3f -> %.3f m: takes %.0f %% of the wheelbase's change", ro0, num["rear_overhang"], r * 100);
                notes.push_back(buf);
            }
            // The cabin behind the first row moves back with the rear axle by the glass share; the rows behind spread.
            if (g > 0) {
                for (const char* k : {"roof_rear", "rear_glass_base"})
                    if (num.count(k) && !given(k)) num[k] += g * delta;
                const double rows = num.count("rows") ? num["rows"] : 1;
                if (rows > 1 && num.count("row_pitch") && !given("row_pitch")) num["row_pitch"] += g * delta / (rows - 1);
                std::snprintf(buf, sizeof buf, "the cabin behind the first row moves %.3f m with the rear axle (%.0f %%)", g * delta, g * 100);
                notes.push_back(buf);
            }
        }
        for (const auto& [k, v] : p.values)
            if (k != "length") num[k] = v;
        num["length"] = num["front_overhang"] + num["wheelbase"] + num["rear_overhang"];
        if (!(num["wheelbase"] > 0.1)) return why = "the wheelbase must be more than 0.1 m", false;
    } else {
        const double L0 = num["length"];
        const double L = given("length") ? p.values.at("length") : L0;
        if (!(L > 0.05)) return why = "the length must be more than 0.05 m", false;
        const double k = L / L0;
        num["_k"] = k;
        if (std::fabs(k - 1) > 1e-9) {
            const double sf = rule("span_follows", 0.6), bf = rule("beam_follows", 0.7);
            const double ks = 1 + sf * (k - 1), kb = 1 + bf * (k - 1);
            for (const char* f : {"first_row", "row_pitch", "htail_span", "htail_root", "htail_tip", "vtail_h", "vtail_root", "vtail_tip", "boom", "mast", "keel"})
                if (num.count(f) && !given(f)) num[f] *= k;
            const std::string family = entry.get("about") ? entry.get("about")->str("family") : std::string();
            if (family == "aircraft") {
                for (const char* f : {"span", "root_chord", "tip_chord", "width"})
                    if (num.count(f) && !given(f)) num[f] *= ks;
                for (const char* f : {"rotor_d", "tail_rotor_d", "arm", "rotor_h"})
                    if (num.count(f) && !given(f)) num[f] *= k;
                std::snprintf(buf, sizeof buf, "length %.3f -> %.3f m: the span follows by %.0f %% (x %.3f), the tail and the rows with the length", L0, L, sf * 100, ks);
            } else {
                for (const char* f : {"width", "freeboard", "draft", "height", "h_point"})
                    if (num.count(f) && !given(f)) num[f] *= kb;
                std::snprintf(buf, sizeof buf, "length %.3f -> %.3f m: the beam, freeboard and draft follow by %.0f %% (x %.3f), the house, mast and keel with the length", L0, L,
                              bf * 100, kb);
            }
            notes.push_back(buf);
        }
        for (const auto& [kk, v] : p.values) num[kk] = v;
    }
    for (const auto& [k, v] : num)
        if (!std::isfinite(v)) return why = "the value " + k + " is not a number", false;
    return true;
}

// ---------------------------------------------------------------- place

ON_Xform Place::xform() const
{
    ON_Xform toFrame;
    toFrame.Rotation(ON_Plane::World_xy, frame);
    return toFrame * ON_Xform::DiagonalTransformation(unitsPerMetre);
}

ON_Xform Place::inverse() const
{
    ON_Xform fromFrame;
    fromFrame.Rotation(frame, ON_Plane::World_xy);
    return ON_Xform::DiagonalTransformation(1.0 / (unitsPerMetre > 0 ? unitsPerMetre : 1)) * fromFrame;
}

std::string Place::text() const
{
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.9g,%.9g,%.9g;%.9g,%.9g,%.9g;%.9g,%.9g,%.9g;%.9g", frame.origin.x, frame.origin.y, frame.origin.z, frame.xaxis.x, frame.xaxis.y,
                  frame.xaxis.z, frame.yaxis.x, frame.yaxis.y, frame.yaxis.z, unitsPerMetre);
    return buf;
}

bool Place::parse(const std::string& s, Place& out)
{
    double v[10];
    if (std::sscanf(s.c_str(), "%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) != 10) return false;
    ON_Plane f(ON_3dPoint(v[0], v[1], v[2]), ON_3dVector(v[3], v[4], v[5]), ON_3dVector(v[6], v[7], v[8]));
    if (!f.IsValid() || !(v[9] > 0)) return false;
    out.frame = f;
    out.unitsPerMetre = v[9];
    return true;
}

ON_Color roleColour(const std::string& role)
{
    if (role == "ground" || role == "waterline") return ON_Color(205, 205, 200);
    if (role == "wheel" || role == "gear") return ON_Color(45, 47, 52);
    if (role == "well") return ON_Color(230, 200, 190);
    if (role == "glass" || role == "screen") return ON_Color(150, 190, 215);
    if (role == "person") return ON_Color(232, 71, 43);
    if (role == "power" || role == "engine") return ON_Color(120, 120, 128);
    if (role == "luggage") return ON_Color(214, 190, 120);
    if (role == "rotor" || role == "sail") return ON_Color(235, 235, 228);
    if (role == "pane") return ON_Color(120, 165, 195);
    if (role == "fitting") return ON_Color(170, 172, 176);
    if (role == "keel" || role == "mast") return ON_Color(80, 82, 88);
    if (role == "window") return ON_Color(60, 78, 92);   // card 67B: the glass patches of the body
    if (role == "seam") return ON_Color(40, 40, 44);
    if (role == "trim") return ON_Color(150, 155, 162);  // card 67D: chrome lines, speed lines, planks
    if (role == "cage") return ON_Color(200, 120, 60);
    return ON_Color(240, 240, 236);
}

// ---------------------------------------------------------------- reading back

namespace {
std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
}  // namespace

bool fromDocument(const Document& doc, const std::vector<const Object*>& objs, Package& out, Place& place, std::string& why)
{
    std::string id;
    for (const Object* o : objs)
        if (o && !(id = userText(*o, kIdKey)).empty()) break;
    if (id.empty()) return why = "none of the objects is part of a vehicle package (made by Vehicle)", false;
    Params params;
    bool haveParams = false, havePlace = false;
    std::vector<const Object*> parts;
    for (const Object& o : doc.objects()) {
        if (userText(o, kIdKey) != id || !o.geometry) continue;
        parts.push_back(&o);
        if (!haveParams) {
            const std::string t = userText(o, kParamsKey);
            if (!t.empty())
                if (auto j = dn::json::parse(t)) haveParams = paramsFromJson(*j, params);
        }
        if (!havePlace) havePlace = Place::parse(userText(o, kPlaceKey), place);
    }
    if (!haveParams) return why = "the vehicle's parts carry no values (Vehicle.Params)", false;
    if (!havePlace) place = Place();
    // The package as its values make it (its numbers, people, notes), then its parts as they are now in the model (the
    // body surfaces are not made again here: the model's are read).
    Params bare = params;
    bare.values["body"] = 0;
    if (!build(bare, out, why)) return false;
    out.num["body"] = params.values.count("body") ? params.values.at("body") : 1.0;
    out.parts.clear();
    const ON_Xform back = place.inverse();
    for (const Object* o : parts) {
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g) continue;
        g->Transform(back);
        Part part;
        part.geometry = std::shared_ptr<const ON_Geometry>(g.release());
        part.role = userText(*o, kRoleKey);
        part.name = userText(*o, kPartKey);
        const std::string n = userText(*o, kPeopleKey);
        part.people = n.empty() ? 0 : std::atoi(n.c_str());
        part.hidden = o->hidden;
        out.parts.push_back(std::move(part));
    }
    return true;
}

}  // namespace dn::vehicle

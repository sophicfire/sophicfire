// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A (docs/commands/batch67_vehicles.md "67A"): the Vehicle command. A vehicle category's package in one step
// (core/Vehicle.h): the ground, the wheels and their arches (or wings, tail, rotors; or hull, keel, mast), people at their
// hip points, power and luggage, the body's and the glass's envelopes; every part an object carrying its role, so the
// package reads back and check vehicle_package measures it. Lengths in the model's units (card 46A), angles in degrees.
//   Vehicle Type=sedan                         the category at its test size, its rear axle on the origin
//   Vehicle Type=sedan Wheelbase=3000          (a millimetre model) the wheelbase dragged: the overhangs follow its rules
//   Vehicle Type=suv Person=1900               people 1.9 m tall
//   Vehicle Type=airliner (a line selected)    the package along the line: its start the rear axle / tail / stern, its
//                                              length the wheelbase (cars) or the length (aircraft, boats); history follows
//                                              the line when it is moved or its end dragged
//   Vehicle Edit Wheelbase=3100                the selected package made again with these values
//   Vehicle Check                              check vehicle_package on the selected package
//   Vehicle List / Describe=pickup
// Card 67C: the parts (core/VehicleParts.h).
//   Vehicle Type=sedan Parts=basic             wheels, rotors, propellers, nacelles, gear, mast and sails only (Parts=none:
//                                              the plain 67A package; full, the default, adds the fittings)
//   Vehicle Type=sedan Wheel.Spokes=7 Wheel.Shape=split Lamp.Shape=round   a part kind's values over the package's
//   Vehicle Part=lamp Face=side.east Along=0.6 Up=0.3 Shape=round Width=180   (a body selected) one part on its named
//                                              face; At=x,y,z for the face's point nearest that; with history: the part
//                                              follows the body. Nothing selected: the part at the origin (or At=).
//   Vehicle Parts List                         the part kinds and their values
// Card 67D: the form languages (core/VehicleLanguage.h).
//   Vehicle Type=sedan Language=wedge          the category shaped by a language: its signature moves change the
//                                              package's numbers and parts before it is built (values given keep theirs)
//   VehicleStyle Language=tailfin              (= Vehicle Language=...) a package selected: made again in that language;
//                                              nothing selected: the language's first test category. Language=none clears
//   Vehicle Language=List / Language=moves / Describe=wedge
// History: every part records how it was made, so MCP set_history_value (wheelbase, length, person ...) and a dragged
// line make the package again in place.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/PartNames.h"
#include "core/Units.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleParts.h"

namespace dn {

namespace {

namespace vh = dn::vehicle;
using Json = vh::Json;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v, int d = 3)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", d, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

double unitsPerMetre(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units()); }

std::string& rememberedType()
{
    static std::string s = "sedan";
    return s;
}

std::string newId()
{
    char buf[64];
    ON_UuidToString(ON_CreateId(), buf);
    return buf;
}

std::vector<ObjectId> partsOf(const Document& doc, const std::string& id)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (userText(o, vh::kIdKey) == id) out.push_back(o.id);
    return out;
}

std::string mainOf(const std::string& category)
{
    Json e;
    std::string why;
    if (!vh::library().resolve(category, e, why)) return "wheelbase";
    const Json* r = e.get("rules");
    return r ? r->str("main", "wheelbase") : std::string("wheelbase");
}

// The package's parts in slot order, placed.
std::vector<std::unique_ptr<ON_Geometry>> placedParts(const vh::Package& pk, const vh::Place& place)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const ON_Xform xf = place.xform();
    for (const vh::Part& part : pk.parts) {
        std::unique_ptr<ON_Geometry> g(part.geometry ? part.geometry->Duplicate() : nullptr);
        if (g) g->Transform(xf);
        out.push_back(std::move(g));
    }
    return out;
}

// The line a package stands on: its start, its direction (level), its length.
bool lineOf(const ON_Geometry& g, ON_3dPoint& from, ON_3dVector& dir, double& length)
{
    const ON_Curve* c = ON_Curve::Cast(&g);
    if (!c || c->IsClosed() || !c->IsLinear()) return false;
    from = c->PointAtStart();
    const ON_3dPoint to = c->PointAtEnd();
    dir = to - from;
    dir.z = 0;
    length = dir.Length();
    return dir.Unitize() && length > 0;
}

vh::Place placeOn(const ON_3dPoint& from, const ON_3dVector& dir, double upm)
{
    vh::Place p;
    ON_3dVector y = ON_CrossProduct(ON_3dVector::ZAxis, dir);
    y.Unitize();
    p.frame = ON_Plane(from, dir, y);
    p.unitsPerMetre = upm;
    return p;
}

// A package's part value ("wheel.diameter") is a length.
bool partValueIsLength(const std::string& key)
{
    std::string kind, value;
    if (!vh::parsePartKey(key, kind, value) || value == "shape") return false;
    if (const vh::PartKind* k = vh::partKind(kind))
        for (const vh::PartValue& v : k->values)
            if (v.key == value) return v.length;
    return false;
}

// "Wheel.Spokes" -> "wheel.spokes" (the kind's id, the value's key); empty when it names none.
std::string partKeyOf(const std::string& word)
{
    std::string kind, value;
    if (!vh::parsePartKey(word, kind, value)) return {};
    return kind + "." + value;
}

// A part placed on a body: the body (model units) scaled to metres, the part made there, scaled back.
std::unique_ptr<ON_Geometry> partOnBody(const vh::PartSpec& spec, const ON_Geometry* body, const PartNames* names, vh::Spot spot, double upm,
                                        std::string& why, std::string* faceUsed = nullptr)
{
    ON_Xform toM = ON_Xform::DiagonalTransformation(1 / upm), back = ON_Xform::DiagonalTransformation(upm);
    std::unique_ptr<ON_Brep> part;
    if (body) {
        std::unique_ptr<ON_Brep> b;
        if (const ON_Brep* br = ON_Brep::Cast(body)) b.reset(br->Duplicate());
        else if (const ON_Extrusion* e = ON_Extrusion::Cast(body)) b.reset(e->BrepForm());
        if (!b) return why = "the body is not a polysurface", nullptr;
        b->Transform(toM);
        if (spot.hasAt) spot.at.Transform(toM);
        vh::FaceFrame ff;
        if (!vh::faceFrame(*b, names, spot, ff, why)) return nullptr;
        if (faceUsed) *faceUsed = ff.name;
        part = vh::makePartOn(spec, *b, names, spot, why);
    } else {
        ON_3dPoint o = spot.hasAt ? spot.at : ON_3dPoint::Origin;
        o.Transform(toM);
        part = vh::makePart(spec, ON_Plane(o, ON_3dVector::XAxis, ON_3dVector::YAxis), why);
    }
    if (!part) return nullptr;
    part->Transform(back);
    return part;
}

// History of a part: the body (its parent) made again, the part found on it again by its face's name.
std::vector<std::unique_ptr<ON_Geometry>> vehiclePartAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto& kinds = vh::partKinds();
    const int at = h.numbers.empty() ? -1 : int(std::lround(h.numbers[0]));
    if (at < 0 || at >= int(kinds.size())) { why = "the part's kind is no longer known"; return out; }
    const vh::PartKind& k = kinds[size_t(at)];
    const double upm = h.value("units_per_metre", 1);
    vh::PartSpec spec;
    spec.kind = k.id;
    vh::Spot spot;
    for (const auto& [key, v] : h.values) {
        if (key == "units_per_metre") continue;
        if (key == "shape") {
            const int i = int(std::lround(v));
            if (i >= 0 && i < int(k.shapes.size())) spec.shape = k.shapes[size_t(i)];
        } else if (key == "along") spot.along = v;
        else if (key == "up") spot.up = v;
        else if (key == "out") spot.out = v / upm;
        else if (key == "turn") spot.turn = v;
        else if (key.rfind("face:", 0) == 0) spot.face = key.substr(5);
        else if (key.rfind("v:", 0) == 0) {
            const std::string vk = key.substr(2);
            bool len = false;
            for (const vh::PartValue& pv : k.values)
                if (pv.key == vk) len = pv.length;
            spec.v[vk] = len ? v / upm : v;
        }
    }
    if (h.points.count("at")) spot.hasAt = true, spot.at = h.point("at");
    if (parents.empty() || !parents[0]) { why = "the part's body is gone"; return out; }
    auto g = partOnBody(spec, parents[0], nullptr, spot, upm, why);
    if (g) out.push_back(std::move(g));
    return out;
}

// History: the package made again from its record (and the line it stands on, when it has one).
std::vector<std::unique_ptr<ON_Geometry>> vehicleAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>& parents, double, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto ids = vh::ids();
    const int at = h.numbers.empty() ? -1 : int(std::lround(h.numbers[0]));
    if (at < 0 || at >= int(ids.size())) { why = "the vehicle's category is no longer in the library"; return out; }
    const double upm = h.value("units_per_metre", 1);
    vh::Params prm;
    prm.category = ids[size_t(at)];
    for (const auto& [k, v] : h.values) {
        if (k == "units_per_metre") continue;
        if (k.rfind("language:", 0) == 0) prm.language = k.substr(9);  // card 67D
        else if (k == "person") prm.person = v / upm;
        else if (k == "detail") prm.detail = v > 1.5 ? "none" : v > 0.5 ? "basic" : "full";
        else if (k.find('.') != std::string::npos) prm.partValues[k] = partValueIsLength(k) ? v / upm : v;
        else prm.values[k] = vh::isLength(k) ? v / upm : v;
    }
    vh::Place place;
    place.unitsPerMetre = upm;
    const ON_3dPoint o = h.point("origin", ON_3dPoint::Origin), x = h.point("xaxis", ON_3dPoint(1, 0, 0)), y = h.point("yaxis", ON_3dPoint(0, 1, 0));
    place.frame = ON_Plane(o, ON_3dVector(x), ON_3dVector(y));
    if (!parents.empty() && parents[0]) {
        ON_3dPoint from;
        ON_3dVector dir;
        double len = 0;
        if (!lineOf(*parents[0], from, dir, len)) { why = "the line the vehicle stands on is no longer a line"; return out; }
        place = placeOn(from, dir, upm);
        prm.values[mainOf(prm.category)] = len / upm;
    }
    vh::Package pk;
    if (!vh::build(prm, pk, why)) return out;
    return placedParts(pk, place);
}

class VehicleCommand : public Command {
public:
    explicit VehicleCommand(bool partOnly = false, bool styleOnly = false) : m_partOnly(partOnly), m_styleOnly(styleOnly) {}
    const char* name() const override { return m_partOnly ? "VehiclePart" : m_styleOnly ? "VehicleStyle" : "Vehicle"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m = vh::Params();
        m.category = rememberedType();
        m_given.clear();
        m_person = -1;
        m_mode = Mode::Make;
        m_typeGiven = false;
        m_detail.clear();
        m_partGiven.clear();
        m_part.clear();
        m_shape.clear();
        m_partValues.clear();
        m_spot = vh::Spot();
        m_language.clear();
        m_languageGiven = false;
        if (m_partOnly) m_mode = Mode::Part;
        std::string said;
        bool given = false;
        // Part= first: the values after it may be the part's (Width= is a part's width then, not the vehicle's).
        {
            std::istringstream pre(args);
            for (std::string w; pre >> w;)
                if (lowerOf(w).rfind("part=", 0) == 0) option(ctx, w, said, given);
        }
        std::istringstream is(args);
        for (std::string w; is >> w;)
            if (lowerOf(w).rfind("part=", 0) != 0) option(ctx, w, said, given);
        if (m_partOnly && m_mode != Mode::Listed) m_mode = Mode::Part;
        if (m_mode == Mode::Part && !m_part.empty() && !ctx.optionsWaiting) return placePart(ctx, said);
        if (m_mode == Mode::Part && m_part.empty()) return cont(said + "Choose the part: Part=wheel, lamp, grille, mirror, handle, wiper, glass, rotor, propeller, nacelle, gear, windows, portholes, mast, sail or rail (Parts=List says each).");
        if (m_mode == Mode::Listed) return {Step::State::Done, {}, said};
        if (m_mode == Mode::Check) return checkSelected(ctx, said);
        if (m_styleOnly) {
            // VehicleStyle: a selected package is made again in the language; with none, the language's first test
            // category.
            if (!m_languageGiven) return cont(said + "Choose the form language: Language=wedge, streamline, tailfin ... (Language=List names them).");
            if (m_mode == Mode::Make && !m_typeGiven) {
                std::string id;
                vh::Params was;
                vh::Place pl;
                if (selectedPackage(ctx, id, was, pl)) m_mode = Mode::Edit;
                else if (!m_language.empty())
                    if (const auto tests = vh::languageTests(m_language); !tests.empty()) m.category = tests.front();
            }
            if (!ctx.optionsWaiting) return run(ctx, said);
        }
        if ((given || m_mode == Mode::Edit) && !ctx.optionsWaiting) return run(ctx, said);
        return cont(said.empty() ? "Choose a category (Type=, List names them) and any of its values, then Enter." : said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            bool given = false;
            option(ctx, in.text, said, given);
            if (m_mode == Mode::Listed) return {Step::State::Done, {}, said};
            if (m_mode == Mode::Check) return checkSelected(ctx, said);
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_mode == Mode::Listed) return {Step::State::Done, {}, {}};
            if (m_mode == Mode::Part && m_part.empty()) return cont("Choose the part first (Part=lamp ...).");
            if (m_mode == Mode::Part) return placePart(ctx, {});
            return run(ctx, {});
        }
        return cont({});
    }

private:
    enum class Mode { Make, Edit, Check, Listed, Part };
    vh::Params m;
    std::map<std::string, double> m_given;  // as typed (model units for lengths)
    double m_person = -1;                   // as typed (model units)
    Mode m_mode = Mode::Make;
    bool m_typeGiven = false;
    // Card 67C.
    std::string m_detail;                        // Parts= (empty: the package's own, or full)
    std::map<std::string, double> m_partGiven;   // Wheel.Spokes= ... as typed (model units for lengths)
    std::string m_part;                          // Part=: one part placed
    std::string m_shape;
    std::map<std::string, double> m_partValues;  // the placed part's values as typed
    vh::Spot m_spot;
    bool m_partOnly = false;                     // VehiclePart: Vehicle Part=...
    // Card 67D.
    bool m_styleOnly = false;                    // VehicleStyle: Vehicle Language=...
    std::string m_language;                      // Language= (empty with m_languageGiven: none)
    bool m_languageGiven = false;

    Prompt prompt() const
    {
        Prompt p;
        p.text = m_mode == Mode::Edit ? "Press Enter to make the selected vehicle again with these values" : "Press Enter to make the package (with a line selected: along the line)";
        p.enterAfterOptions = true;
        if (m_mode == Mode::Part) {
            p.text = m_part.empty() ? std::string("Choose the part (Part=wheel, lamp, grille ...; Parts=List says each)") : "Press Enter to place the " + m_part + " (on the selected body's face: Face=, Along=, Up=, or At=)";
            p.options = {{"Part", m_part}, {"Face", m_spot.face}, {"Along", fmt(m_spot.along)}, {"Up", fmt(m_spot.up)}, {"Out", fmt(m_spot.out)}};
            if (const vh::PartKind* k = vh::partKind(m_part); k && !k->shapes.empty()) p.options.push_back({"Shape", m_shape.empty() ? k->shapes.front() : m_shape});
            return p;
        }
        p.options = {{"Type", m.category}, {"Person", m_person > 0 ? fmt(m_person) : "1.75 m"}, {"Parts", m_detail.empty() ? "full" : m_detail}, {"Edit", ""}, {"Check", ""},
                     {"List", ""}, {"Describe", ""}, {"Part", ""}, {"Language", m_language.empty() ? "none" : m_language}};
        if (m_styleOnly && !m_languageGiven) p.text = "Choose the form language (Language=wedge ...; Language=List names them)";
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    void option(CommandContext& ctx, const std::string& text, std::string& said, bool& given)
    {
        const size_t eq = text.find('=');
        const std::string raw = eq == std::string::npos ? text : text.substr(0, eq);
        const std::string key = lowerOf(raw), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "part") {
            const vh::PartKind* k = vh::partKind(value);
            if (!k) {
                said += "Vehicle: no part \"" + value + "\" (Parts=List names them).\n";
                return;
            }
            m_part = k->id;
            m_mode = Mode::Part;
            if (m_spot.face.empty()) m_spot.face = k->face;
            given = true;
            return;
        }
        if (key == "language" || key == "style") {
            // Card 67D: a form language.
            const std::string v = lowerOf(value);
            if (v == "list" || value.empty()) {
                said += vh::languagesListText();
                m_mode = Mode::Listed;
                return;
            }
            if (v == "moves") {
                said += vh::languageMovesText();
                m_mode = Mode::Listed;
                return;
            }
            if (v == "none") {
                m_language.clear();
                m_languageGiven = given = true;
                return;
            }
            const std::string id = vh::languageOf(value);
            if (id.empty()) {
                said += "Vehicle: no form language \"" + value + "\" (Language=List names them).\n";
                return;
            }
            m_language = id;
            m_languageGiven = given = true;
            return;
        }
        if (key == "parts" || key == "detail") {
            const std::string v = lowerOf(value);
            if (v == "list" || value.empty()) {
                said += partsListText();
                m_mode = Mode::Listed;
                return;
            }
            if (v != "full" && v != "basic" && v != "none") {
                said += "Vehicle: Parts= is full, basic or none (or List).\n";
                return;
            }
            m_detail = v;
            given = true;
            return;
        }
        if (m_mode == Mode::Part) {
            if (key == "face") {
                m_spot.face = value;
                return;
            }
            if (key == "shape") {
                const vh::PartKind* k = vh::partKind(m_part);
                if (!k || vh::shapeIndex(*k, value) < 0) {
                    said += "Vehicle: the " + m_part + " has no shape \"" + value + "\".\n";
                    return;
                }
                m_shape = lowerOf(value);
                return;
            }
            if (key == "at") {
                double x = 0, y = 0, z = 0;
                if (std::sscanf(value.c_str(), "%lf,%lf,%lf", &x, &y, &z) >= 2) {
                    m_spot.hasAt = true;
                    m_spot.at = ON_3dPoint(x, y, z);
                } else {
                    said += "Vehicle: At= is a point x,y,z.\n";
                }
                return;
            }
        }
        if (key == "list") {
            said += vh::listText();  // card 67E: shared with describe_style kind=vehicle
            m_mode = Mode::Listed;
            return;
        }
        if (key == "describe") {
            m_mode = Mode::Listed;
            if (lowerOf(value) == "schema") {
                said += "The package's values (lengths in the model's units, angles in degrees):";
                for (const std::string& f : vh::numberFields()) said += " " + f;
                said += "\nThe criteria's measures:";
                for (const auto& [n, w] : vh::measureNames()) said += "\n  " + n + ": " + w;
                return;
            }
            const std::string d = vh::describeText(value.empty() ? m.category : value);
            said += d.empty() ? "Vehicle: no category \"" + value + "\" (List names them)." : d;
            return;
        }
        if (key == "edit") {
            m_mode = Mode::Edit;
            return;
        }
        if (key == "check") {
            m_mode = Mode::Check;
            return;
        }
        if (key == "type" || key == "category") {
            const std::string id = vh::idOf(value);
            if (id.empty()) {
                said += "Vehicle: no category \"" + value + "\" (List names them).";
                return;
            }
            m.category = id;
            m_typeGiven = given = true;
            return;
        }
        double v = 0;
        char* end = nullptr;
        if (!value.empty()) v = std::strtod(value.c_str(), &end);
        const bool isNumber = !value.empty() && end && *end == 0 && std::isfinite(v);
        if (m_mode == Mode::Part && isNumber) {
            if (key == "along") return void(m_spot.along = v);
            if (key == "up") return void(m_spot.up = v);
            if (key == "out") return void(m_spot.out = v);
            if (key == "turn") return void(m_spot.turn = v);
            if (const vh::PartKind* k = vh::partKind(m_part))
                if (const std::string pv = vh::partValueOf(*k, raw); !pv.empty()) {
                    m_partValues[pv] = v;
                    return;
                }
        }
        // A part kind's value for the package: Wheel.Spokes=7, Wheel.Shape=split.
        if (raw.find('.') != std::string::npos) {
            const std::string pk = partKeyOf(raw);
            if (pk.empty()) {
                said += "Vehicle: no part value " + raw + " (Parts=List names them).\n";
                return;
            }
            std::string kind, what;
            vh::parsePartKey(pk, kind, what);
            if (what == "shape") {
                const vh::PartKind* k = vh::partKind(kind);
                const int i = k ? vh::shapeIndex(*k, value) : -1;
                if (i < 0) {
                    said += "Vehicle: the " + kind + " has no shape \"" + value + "\".\n";
                    return;
                }
                m_partGiven[pk] = i;
            } else if (isNumber) {
                m_partGiven[pk] = v;
            } else {
                said += "Vehicle: " + raw + "= takes a number.\n";
                return;
            }
            given = true;
            return;
        }
        if (key == "person" || key == "stature") {
            if (!isNumber || !(v > 0)) {
                said += "Vehicle: Person= is a stature in the model's units.\n";
                return;
            }
            m_person = v;
            given = true;
            return;
        }
        const std::string field = vh::fieldOf(raw);
        if (field.empty() || !isNumber) {
            said += "Vehicle: unknown input " + text + " (Type=ID, Person=, any package value such as Wheelbase=, Length=, Track=, WheelD=, FrontOverhang=, Span=; Edit, Check, List, Describe=ID).\n";
            (void)ctx;
            return;
        }
        m_given[field] = v;
        given = true;
    }

    // The selected package: its id, params and place.
    bool selectedPackage(const CommandContext& ctx, std::string& id, vh::Params& params, vh::Place& place) const
    {
        for (ObjectId sid : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(sid);
            if (!o) continue;
            const std::string pid = userText(*o, vh::kIdKey);
            if (pid.empty()) continue;
            auto j = dn::json::parse(userText(*o, vh::kParamsKey));
            if (!j || !vh::paramsFromJson(*j, params)) continue;
            if (!vh::Place::parse(userText(*o, vh::kPlaceKey), place)) place = vh::Place();
            id = pid;
            return true;
        }
        return false;
    }

    Step checkSelected(CommandContext& ctx, std::string said)
    {
        std::vector<const Object*> objs;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id)) objs.push_back(o);
        vh::Package pk;
        vh::Place place;
        std::string why;
        if (objs.empty() || !vh::fromDocument(ctx.doc, objs, pk, place, why))
            return {Step::State::Cancelled, {}, said + "Vehicle Check: select a package Vehicle made (" + (why.empty() ? std::string("nothing selected") : why) + ")."};
        const auto items = vh::check(pk);
        std::string msg = said + vh::checkText(items) + "\n" + vh::fitId(pk, pk.category).text();
        if (!pk.language.empty()) msg += "\n" + vh::fitId(pk, pk.language).text();
        if (pk.n("body", 1) > 0.5) msg += "\nThe body surfaces (check vehicle_surface):\n" + vh::checkText(vh::checkSurface(pk));
        return {Step::State::Done, {}, msg};
    }

    static std::string partsListText()
    {
        std::string s = "Vehicle parts (Vehicle Part=KIND on a selected body's face; for a package: Kind.Value=, e.g. Wheel.Spokes=7):";
        for (const vh::PartKind& k : vh::partKinds()) {
            s += "\n  " + k.id + " - " + k.name + " " + k.nameZh + ": " + k.what + " (usually on " + k.face + ")";
            if (!k.shapes.empty()) {
                s += "\n      Shape:";
                for (const std::string& x : k.shapes) s += " " + x;
            }
            s += "\n     ";
            for (const vh::PartValue& v : k.values) s += " " + v.key + "=" + fmt(v.def) + (v.length ? " m" : "");
        }
        return s;
    }

    Step placePart(CommandContext& ctx, std::string said)
    {
        const vh::PartKind* k = vh::partKind(m_part);
        if (!k) return {Step::State::Cancelled, {}, said + "Vehicle Part: no such part."};
        const double upm = unitsPerMetre(ctx.doc);
        vh::PartSpec spec;
        spec.kind = k->id;
        spec.shape = m_shape;
        for (const auto& [key, v] : m_partValues) {
            bool len = false;
            for (const vh::PartValue& pv : k->values)
                if (pv.key == key) len = pv.length;
            spec.v[key] = len ? v / upm : v;
        }
        vh::Spot spot = m_spot;
        spot.out = m_spot.out / upm;
        // The body: the first selected polysurface.
        const Object* body = nullptr;
        for (ObjectId sid : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(sid); o && o->geometry && (ON_Brep::Cast(o->geometry.get()) || ON_Extrusion::Cast(o->geometry.get()))) {
                body = o;
                break;
            }
        std::string why, face;
        std::shared_ptr<const PartNames> names = body ? partNamesOf(*body, ctx.doc.absoluteTolerance()) : nullptr;
        auto g = partOnBody(spec, body ? body->geometry.get() : nullptr, names.get(), spot, upm, why, &face);
        if (!g) return {Step::State::Cancelled, {}, said + "Vehicle Part: " + why + "."};
        const ObjectId bodyId = body ? body->id : 0;
        const std::string bodyPackage = body ? userText(*body, vh::kIdKey) : std::string();
        body = nullptr;  // adding objects may move them
        ctx.doc.beginUndo("Vehicle Part " + k->id);
        const ObjectId oid = ctx.doc.add(*g);
        if (!oid) {
            ctx.doc.endUndo();
            return {Step::State::Cancelled, {}, said + "Vehicle Part: the part could not be added."};
        }
        ctx.doc.setObjectName(oid, "Vehicle part / " + k->id + (face.empty() ? std::string() : " on " + face));
        ctx.doc.setObjectColor(oid, vh::roleColour(k->role));
        std::vector<std::pair<std::string, std::string>> us = {{vh::kRoleKey, k->role}, {vh::kPartKey, k->id}};
        if (bodyId) {
            const std::string& pid = bodyPackage;
            if (!pid.empty()) us.push_back({"Vehicle.On", pid});
        }
        ctx.doc.setObjectUserStrings(oid, std::move(us));
        int recorded = 0;
        if (bodyId) {
            HistoryRecord rec;
            rec.command = "VehiclePart";
            const auto& kinds = vh::partKinds();
            rec.numbers = {double(k - kinds.data())};
            rec.values["units_per_metre"] = upm;
            if (!m_shape.empty()) rec.values["shape"] = vh::shapeIndex(*k, m_shape);
            rec.values["along"] = m_spot.along;
            rec.values["up"] = m_spot.up;
            rec.values["out"] = m_spot.out;
            rec.values["turn"] = m_spot.turn;
            rec.values["face:" + face] = 1;
            for (const auto& [key, v] : m_partValues) rec.values["v:" + key] = v;
            if (m_spot.hasAt) {
                ON_3dPoint a = m_spot.at;
                a.Transform(ON_Xform::DiagonalTransformation(1 / upm));
                rec.points["at"] = a;
            }
            recorded = recordHistory(ctx.doc, {oid}, {bodyId}, rec, true);
        }
        ctx.doc.endUndo();
        ctx.doc.setSelection({oid});
        std::string msg = said + "Vehicle Part: a " + k->name + " (" + k->nameZh + ")";
        if (bodyId) msg += " on face " + face + " of object " + std::to_string(bodyId) + (recorded ? " (with history: it follows the body)" : "");
        else msg += " at " + std::string(m_spot.hasAt ? "the point given" : "the origin") + " (select a body to place it on a face)";
        msg += ".";
        return {Step::State::Done, {}, msg};
    }

    Step run(CommandContext& ctx, std::string said)
    {
        const double upm = unitsPerMetre(ctx.doc);
        vh::Params params = m;
        vh::Place place;
        place.unitsPerMetre = upm;
        std::string id = newId();
        std::vector<ObjectId> old;
        ObjectId lineId = 0;
        if (m_mode == Mode::Edit) {
            vh::Params was;
            if (!selectedPackage(ctx, id, was, place)) return {Step::State::Cancelled, {}, said + "Vehicle Edit: select a package Vehicle made."};
            if (!m_typeGiven) params.category = was.category;
            params.values = params.category == was.category ? was.values : std::map<std::string, double>();
            params.person = was.person;
            params.detail = was.detail;
            params.partValues = was.partValues;
            params.language = was.language;
            old = partsOf(ctx.doc, id);
            // It keeps standing on its line, if it had one.
            for (ObjectId pid : old)
                if (const Object* o = ctx.doc.find(pid))
                    if (const HistoryRecord* r = historyOf(*o); r && !r->parents.empty())
                        if (const Object* line = ctx.doc.findUuid(r->parents[0])) lineId = line->id;
        }
        for (const auto& [k, v] : m_given) params.values[k] = vh::isLength(k) ? v / upm : v;
        if (m_person > 0) params.person = m_person / upm;
        if (!m_detail.empty()) params.detail = m_detail;
        for (const auto& [k, v] : m_partGiven) params.partValues[k] = partValueIsLength(k) ? v / upm : v;
        if (m_languageGiven) params.language = m_language;
        // On a selected line: along it, its length the main dimension.
        if (m_mode == Mode::Make)
            for (ObjectId sid : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(sid); o && o->geometry) {
                    ON_3dPoint from;
                    ON_3dVector dir;
                    double len = 0;
                    if (lineOf(*o->geometry, from, dir, len)) {
                        lineId = sid;
                        break;
                    }
                }
        if (lineId) {
            const Object* o = ctx.doc.find(lineId);
            ON_3dPoint from;
            ON_3dVector dir;
            double len = 0;
            if (o && o->geometry && lineOf(*o->geometry, from, dir, len)) {
                place = placeOn(from, dir, upm);
                params.values[mainOf(params.category)] = len / upm;
                said += "Along the selected line: its length is the " + mainOf(params.category) + " (" + fmt(len) + ").\n";
            } else {
                lineId = 0;
            }
        }
        vh::Package pk;
        std::string why;
        if (!vh::build(params, pk, why)) return {Step::State::Cancelled, {}, said + "Vehicle: " + why + "."};
        auto geoms = placedParts(pk, place);
        ctx.doc.beginUndo(std::string("Vehicle ") + (m_mode == Mode::Edit ? "Edit " : "") + pk.category);
        for (ObjectId oid : old) ctx.doc.remove(oid);
        const std::string paramsText = dn::json::write(vh::paramsJson(params));
        std::vector<ObjectId> made;
        for (size_t i = 0; i < geoms.size(); ++i) {
            if (!geoms[i]) {
                made.push_back(0);
                continue;
            }
            const vh::Part& part = pk.parts[i];
            const ObjectId oid = ctx.doc.add(*geoms[i]);
            made.push_back(oid);
            if (!oid) continue;
            ctx.doc.setObjectName(oid, "Vehicle / " + pk.category + " / " + part.name);
            ctx.doc.setObjectColor(oid, vh::roleColour(part.role));
            std::vector<std::pair<std::string, std::string>> us = {{vh::kIdKey, id}, {vh::kRoleKey, part.role}, {vh::kPartKey, part.name}, {vh::kParamsKey, paramsText},
                                                                   {vh::kPlaceKey, place.text()}};
            if (part.people) us.push_back({vh::kPeopleKey, std::to_string(part.people)});
            ctx.doc.setObjectUserStrings(oid, std::move(us));
            // Card 67B: the envelopes the body surfaces replace, and the body's cage, are kept hidden (Show brings them).
            if (part.hidden) ctx.doc.setState(oid, true, false);
        }
        // History: the category, the main dimension and the values given, so set_history_value and the line remake it.
        HistoryRecord rec;
        rec.command = "Vehicle";
        const auto all = vh::ids();
        rec.numbers = {double(std::find(all.begin(), all.end(), pk.category) - all.begin())};
        rec.values["units_per_metre"] = upm;
        rec.values["person"] = params.person * upm;
        const std::string main = mainOf(pk.category);
        rec.values[main] = pk.n(main) * upm;
        for (const auto& [k, v] : params.values) rec.values[k] = vh::isLength(k) ? v * upm : v;
        // Card 67B: the body's section values too (none of them follows a rule), so set_history_value roof=, belt=,
        // shoulder=, crown= ... makes the body again.
        // Card 67D: a value a form language moved is left to the language (it moves it again from the category's when
        // the package is made again), unless the user gave it.
        auto byLanguage = [&](const std::string& k) { return pk.languageMoved.count(k) > 0 && !params.values.count(k); };
        for (const char* k : {"roof", "belt", "nose", "deck", "tumblehome", "shoulder", "crown", "belt_rise", "plan_round", "plan_round_rear", "corner", "gap_w", "gap_d",
                              "gap_cut", "body"})
            if (!rec.values.count(k) && pk.num.count(k) && !byLanguage(k)) rec.values[k] = vh::isLength(k) ? pk.num.at(k) * upm : pk.num.at(k);
        for (const auto& [k, def] : std::map<std::string, double>{{"shoulder", 0.035}, {"crown", 0.03}, {"gap_w", 0.004}, {"gap_d", 0.006}, {"gap_cut", 0}, {"body", 1}})
            if (!rec.values.count(k) && !byLanguage(k) && (pk.family == "car" || (k != "shoulder" && k != "crown"))) rec.values[k] = vh::isLength(k) ? def * upm : def;
        if (!params.language.empty()) rec.values["language:" + params.language] = 1;
        if (params.detail != "full") rec.values["detail"] = params.detail == "basic" ? 1 : 2;
        for (const auto& [k, v] : params.partValues) rec.values[k] = partValueIsLength(k) ? v * upm : v;
        rec.points["origin"] = place.frame.origin;
        rec.points["xaxis"] = ON_3dPoint(place.frame.xaxis);
        rec.points["yaxis"] = ON_3dPoint(place.frame.yaxis);
        std::vector<ObjectId> parents;
        if (lineId) parents.push_back(lineId);
        const int recorded = recordHistory(ctx.doc, made, parents, rec, true);
        ctx.doc.endUndo();
        std::vector<ObjectId> sel;
        for (ObjectId oid : made)
            if (oid) sel.push_back(oid);
        ctx.doc.setSelection(sel);
        rememberedType() = pk.category;
        std::string msg = said;
        msg += "Vehicle " + std::string(m_mode == Mode::Edit ? "made again: " : "") + pk.name + " (" + pk.nameZh + "): " + std::to_string(sel.size()) + " parts (one undo step";
        msg += recorded ? ", with history)" : ")";
        const double L = pk.n("length");
        msg += ", length " + fmt(L * upm) + " " + unitsShort(ctx.doc.units());
        if (pk.n("wheelbase") > 0 && pk.family != "aircraft" && pk.family != "boat") msg += ", wheelbase " + fmt(pk.n("wheelbase") * upm);
        msg += ".";
        for (const std::string& n : pk.notes) msg += "\n  " + n;
        msg += "\n" + vh::fitId(pk, pk.category).text();
        if (!pk.language.empty()) msg += "\n" + vh::fitId(pk, pk.language).text();  // card 67D: the language's own criteria
        msg += "\n" + vh::checkText(vh::check(pk));
        if (pk.n("body", 1) > 0.5) {
            // Card 67B: what the body surfaces are and how they reflect (check vehicle_surface gives every item).
            int shells = 0, hidden = 0;
            for (const vh::Part& part : pk.parts) shells += part.role == "shell", hidden += part.hidden;
            const auto items = vh::checkSurface(pk);
            int fails = 0;
            for (const auto& it : items) fails += it.level == "fail";
            msg += "\nBody: " + std::to_string(shells) + " surfaces made from a cage of sections (" + std::to_string(hidden) +
                   " package envelopes and the cage hidden); check vehicle_surface: " + (fails ? std::to_string(fails) + " items fail" : std::string("every item passes"));
            for (const auto& it : items)
                if (it.level == "fail" || it.item == "weight" || it.item == "highlight_wobbles") msg += "\n  " + it.item + ": " + it.text;
        }
        msg += "\nAgain with other values: select it, Vehicle Edit " + std::string(main == "wheelbase" ? "Wheelbase=" : "Length=") + fmt(pk.n(main) * upm * 1.05) +
               " (or set_history_value " + main + ").";
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Vehicle", dn::VehicleCommand())
DN_COMMAND("VehiclePart", dn::VehicleCommand(true))
DN_COMMAND("VehicleStyle", dn::VehicleCommand(false, true))  // card 67D
DN_HISTORY("Vehicle", dn::vehicleAgain)
DN_HISTORY("VehiclePart", dn::vehiclePartAgain)

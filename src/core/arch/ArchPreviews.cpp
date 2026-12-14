// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65A: the test masses and the styles' ready-made pictures (ArchPreviews.h).
#include "core/arch/ArchPreviews.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/MassForm.h"
#include "core/arch/StyleSheet.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::arch::previews {

namespace {

ON_Brep* boxBrep(double w, double d, double h)
{
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(w, 0, 0), ON_3dPoint(w, d, 0), ON_3dPoint(0, d, 0),
                             ON_3dPoint(0, 0, h), ON_3dPoint(w, 0, h), ON_3dPoint(w, d, h), ON_3dPoint(0, d, h)};
    return ON_BrepBox(c);
}

}  // namespace

const std::vector<std::string>& massNames()
{
    static const std::vector<std::string> n = {"house", "slab", "tower", "plot", "curved"};
    return n;
}

std::string massWhat(const std::string& name)
{
    if (name == "house") return "a low house, 12 x 9 x 7 m";
    if (name == "slab") return "a slab, 30 x 18 x 12 m";
    if (name == "tower") return "a tower, 30 x 30 x 80 m";
    if (name == "plot") return "an enclosed plot, 40 x 40 m, 6 m high";
    if (name == "curved") return "a curved flow mass, 36 x 20 m, 15 m high";
    return name;
}

std::shared_ptr<const ON_Geometry> testMass(const std::string& name, double u, std::string* why)
{
    if (name == "house") return std::shared_ptr<const ON_Geometry>(boxBrep(12 * u, 9 * u, 7 * u));
    if (name == "slab") return std::shared_ptr<const ON_Geometry>(boxBrep(30 * u, 18 * u, 12 * u));
    if (name == "tower") return std::shared_ptr<const ON_Geometry>(boxBrep(30 * u, 30 * u, 80 * u));
    if (name == "plot") return std::shared_ptr<const ON_Geometry>(boxBrep(40 * u, 40 * u, 6 * u));
    if (name == "curved") {
        // A batch 59 flow form (MassForm Form=flow) over a 36 x 20 m footprint: a little swell, a sway, a smaller top.
        mass::Request rq;
        rq.plan.outer = {ON_2dPoint(0, 0), ON_2dPoint(36 * u, 0), ON_2dPoint(36 * u, 20 * u), ON_2dPoint(0, 20 * u)};
        rq.height = 15 * u;
        rq.storeyHeight = 3.75 * u;
        rq.storeys = 4;
        rq.m = u;
        rq.tol = 0.001 * u;
        rq.form.kind = "flow";
        rq.form.swell = 0.12;
        rq.form.sway = 2.5;
        rq.form.top = 0.85;
        mass::Form f = mass::makeForm(rq);
        if (!f.ok) {
            if (why) *why = "the flow mass: " + f.why;
            return nullptr;
        }
        for (auto& p : f.pieces)
            if (p.brep && p.shown && p.brep->IsSolid()) return std::shared_ptr<const ON_Geometry>(p.brep.release());
        if (why) *why = "the flow mass made no closed solid";
        return nullptr;
    }
    if (why) *why = "no test mass \"" + name + "\" (house, slab, tower, plot, curved)";
    return nullptr;
}

Tile makeTileOn(const std::string& styleToken, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double unitsPerMetre,
                const std::string& detail, bool titled, const std::atomic<bool>* cancel, const std::string& typology)
{
    Tile t;
    dn::Document doc;
    doc.setUnits(std::fabs(unitsPerMetre - 1) < 1e-9 ? ON::LengthUnitSystem::Meters : ON::LengthUnitSystem::Millimeters);
    const double docUnits = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    if (std::fabs(docUnits - unitsPerMetre) > 1e-6 * unitsPerMetre) {
        t.why = "the masses' units are neither metres nor millimetres";
        return t;
    }
    doc.setAbsoluteTolerance(0.001 * unitsPerMetre);
    if (cancel && cancel->load()) return t.why = "cancelled", t;
    const auto t0 = std::chrono::steady_clock::now();
    style::SheetResult sr;
    std::string why;
    if (!style::styleSheet(masses, {styleToken}, &doc, sr, why, detail, typology)) {
        t.why = why;
        return t;
    }
    t.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (cancel && cancel->load()) return t.why = "cancelled", t;
    if (sr.steps.empty() || sr.buildings.empty()) {
        t.why = sr.notes.empty() ? std::string("nothing made") : sr.notes.front();
        return t;
    }
    t.notes = sr.notes;
    t.id = sr.styles.front();
    style::Json st;
    std::string w;
    if (style::resolve(t.id, st, w)) {
        t.name = style::text(st, "about", "name", t.id);
        t.nameZh = style::text(st, "about", "name_zh");
    }
    DiagramStep step = std::move(sr.steps.front());
    if (!titled) step.title.clear(), step.caption.clear();
    t.request.steps = {std::move(step)};
    static const DiagramStyle lone = [] {
        DiagramStyle d = style::sheetDiagramStyle();
        d.drawNumber = false;  // card 58A: one picture alone, not "01"
        return d;
    }();
    t.request.style = &lone;
    t.request.metersPerUnit = 1 / unitsPerMetre;
    t.request.columns = 1;
    t.building = std::move(sr.buildings.front());
    // style_fit with the style as the sheet read it (a mix or a written one: the token resolved again).
    style::Json fitStyle;
    if (style::resolve(styleToken, fitStyle, w) || style::resolve(t.id, fitStyle, w)) t.fit = fit::fit(t.building, fitStyle);
    t.ok = true;
    return t;
}

Tile makeTile(const std::string& style, const std::string& mass, const std::string& detail, bool titled, const std::atomic<bool>* cancel,
              const std::string& typology)
{
    std::string why;
    const auto g = testMass(mass, 1000, &why);
    if (!g) {
        Tile t;
        t.why = why;
        return t;
    }
    return makeTileOn(style, {g}, 1000, detail, titled, cancel, typology);
}

std::vector<std::string> previewIds()
{
    std::vector<std::string> out;
    for (const std::string& id : style::libraryIds())
        if (id != "neutral") out.push_back(id);
    return out;
}

std::string styleHash(const std::string& id, std::string* why)
{
    style::Json st;
    std::string w;
    if (!style::resolve(id, st, w)) {
        if (why) *why = w;
        return {};
    }
    const std::string text = json::write(st);
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

Meta metaOf(const Tile& t, const std::string& hash)
{
    Meta m;
    m.id = t.id;
    m.hash = hash;
    m.name = t.name;
    m.nameZh = t.nameZh;
    m.made = t.ok;
    m.why = t.why;
    m.passed = t.fit.passed;
    m.total = t.fit.total();
    for (const auto& r : t.fit.rows)
        if (!r.pass) m.misses.push_back(r.measure + ": " + r.miss);
    m.fit = t.fit.error.empty() ? t.fit.text() : t.fit.error;
    m.seconds = t.seconds;
    return m;
}

std::string metaJson(const Meta& m)
{
    using Json = json::Value;
    Json j = Json::object();
    j.set("id", Json::string(m.id));
    j.set("hash", Json::string(m.hash));
    j.set("name", Json::string(m.name));
    j.set("name_zh", Json::string(m.nameZh));
    j.set("mass", Json::string(m.mass));
    j.set("made", Json::boolean(m.made));
    if (!m.why.empty()) j.set("why", Json::string(m.why));
    j.set("passed", Json::number(m.passed));
    j.set("total", Json::number(m.total));
    Json mi = Json::array();
    for (const auto& s : m.misses) mi.push(Json::string(s));
    j.set("misses", mi);
    j.set("fit", Json::string(m.fit));
    j.set("seconds", Json::number(std::round(m.seconds * 100) / 100));
    return json::write(j, 1) + "\n";
}

bool readMeta(const std::string& text, Meta& out, std::string& why)
{
    using Json = json::Value;
    const auto j = json::parse(text, &why);
    if (!j || !j->isObject()) {
        if (why.empty()) why = "not a JSON object";
        return false;
    }
    out = Meta{};
    out.id = j->str("id");
    out.hash = j->str("hash");
    out.name = j->str("name");
    out.nameZh = j->str("name_zh");
    out.mass = j->str("mass", "slab");
    if (const Json* v = j->get("made"); v && v->isBool()) out.made = v->b;
    out.why = j->str("why");
    out.passed = int(j->num("passed"));
    out.total = int(j->num("total"));
    if (const Json* a = j->get("misses"); a && a->isArray())
        for (const Json& s : a->items) out.misses.push_back(s.s);
    out.fit = j->str("fit");
    out.seconds = j->num("seconds");
    if (out.id.empty() || out.hash.empty()) return why = "no id or hash", false;
    return true;
}

}  // namespace dn::arch::previews

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65C (docs/commands/batch65_arch_style_quality.md "65C"): a style's type and scale. The typology layer in the
// format; Keep warns with the right numbers (a siheyuan on a 12 m block "about 4 storeys"); Regroup on the 40 x 40 m
// plot lays out a one-storey courtyard ring for the siheyuan, a round ring for the tulou and so on, and each type
// style's type criteria pass on it; ArchStyle Typology=Regroup keeps the original mass on its own layer, builds on the
// new masses, and one Undo takes it all back; the option is remembered only when the command builds; the type's
// measures on hand-built geometry.
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/BrepWhere.h"
#include "core/Check.h"
#include "core/Features.h"
#include "core/ObjectInfo.h"
#include "core/PartNames.h"
#include "core/Document.h"
#include "core/SolidOrientation.h"
#include "core/StyleFit.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchTypology.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
namespace ty = dn::arch::typology;
using Json = dn::json::Value;

namespace {

using Geo = std::shared_ptr<const ON_Geometry>;

Geo box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return Geo(ON_BrepBox(c));
}

Json styleOf(const std::string& id)
{
    Json s;
    std::string why;
    CHECK(st::resolve(id, s, why));
    return s;
}

double measureOf(const af::Building& b, const std::string& name, bool* ok = nullptr)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) {
            if (ok) *ok = true;
            return v;
        }
    if (ok) *ok = false;
    return -1;
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// The styles card 65C gives a typology, and the measures that check their type.
const std::vector<std::string>& typeStyles()
{
    static const std::vector<std::string> v = {"beijing-siheyuan", "huizhou", "jiangnan", "lingnan", "hakka-tulou", "weiwu", "shoin", "roman-domus", "monastery-cloister"};
    return v;
}
bool typeMeasure(const std::string& m)
{
    static const std::set<std::string> t = {"storeys", "court_share", "court_count", "ring_plan", "court_gallery", "eave_height", "court_depth"};
    return t.count(m) > 0;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
};

}  // namespace

// The layer in the format: its plan types are the code's, the type styles write it and validate, the five measures are
// registered and listed in the criteria's enum.
TEST(arch65c_typology_layer_and_format)
{
    bool layer = false;
    for (const auto& [name, zh] : st::layers()) layer = layer || (name == "typology" && zh == "类型和尺度");
    CHECK(layer);
    const Json* t = st::schema().get("layers") ? st::schema().get("layers")->get("typology") : nullptr;
    CHECK(t != nullptr);
    std::set<std::string> plans;
    if (t)
        if (const Json* p = t->get("plan"))
            if (const Json* v = p->get("values"))
                for (const Json& x : v->items) plans.insert(x.s);
    CHECK(plans == std::set<std::string>(ty::planTypes().begin(), ty::planTypes().end()));
    for (const std::string& id : typeStyles()) {
        const auto own = dn::json::parse(st::libraryText(id));
        CHECK(own.has_value());
        if (!own) continue;
        CHECK(own->get("typology") != nullptr);  // written in the style itself
        const auto problems = st::validate(*own);
        if (!problems.empty()) std::printf("    %s: %s\n", id.c_str(), problems.front().c_str());
        CHECK(problems.empty());
        const ty::Spec s = ty::read(styleOf(id));
        CHECK(s.has && !s.note.empty() && !s.noteZh.empty() && s.storeys >= 1 && s.sizeMax > s.sizeMin);
        // 3-5 criteria of its own, at least one on the type.
        const Json* rec = own->get("recognition");
        const Json* list = rec ? rec->get("criteria") : nullptr;
        CHECK(list && list->items.size() >= 3 && list->items.size() <= 5);
        bool onType = false;
        if (list)
            for (const Json& c : list->items) onType = onType || typeMeasure(c.str("measure"));
        CHECK(onType);
    }
    CHECK(ty::read(styleOf("modernist")).has == false);  // a facade style keeps its masses
    const auto names = af::measureNames();
    for (const std::string& n : ty::measureNames()) {
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
        const dn::form::MeasureKind* k = dn::form::measureKind(n);
        CHECK(k != nullptr && contains(k->what, "[architecture]"));
    }
    // A misspelt plan type is caught by the format.
    Json bad = Json::object();
    bad.set("id", Json::string("bad-type"));
    bad.set("parent", Json::string("neutral"));
    Json tl = Json::object();
    tl.set("plan", Json::string("hexagon"));
    bad.set("typology", tl);
    const auto pr = st::validate(bad);
    CHECK(!pr.empty() && contains(pr.front(), "typology.plan"));
}

// Keep: the mass stays and the warning gives the numbers.
TEST(arch65c_keep_warns_with_the_numbers)
{
    const Json sh = styleOf("beijing-siheyuan");
    // The slab, 30 x 18 x 12 m: about 4 storeys under the siheyuan's heights (ground 3.6, typical and top 3.2).
    ty::MassShape slab;
    slab.ok = true, slab.width = 30, slab.depth = 18, slab.height = 12;
    ty::Judgement j = ty::judge(sh, slab);
    CHECK(j.poor && j.storeys == 4);
    CHECK(!j.en.empty() && contains(j.en[0], "12 m high") && contains(j.en[0], "about 4 storeys") && contains(j.en[0], "one storey of halls round a square court"));
    CHECK(!j.zh.empty() && contains(j.zh[0], "北京四合院是一层的围院") && contains(j.zh[0], "高 12 米") && contains(j.zh[0], "约 4 层"));
    CHECK(contains(j.en.back(), "Typology=Regroup"));
    // The house, 12 x 9 x 7 m: two storeys and too small for the court.
    ty::MassShape house;
    house.ok = true, house.width = 12, house.depth = 9, house.height = 7;
    j = ty::judge(sh, house);
    CHECK(j.poor && j.storeys == 2);
    bool small = false;
    for (const auto& l : j.zh) small = small || (contains(l, "12 × 9 米") && contains(l, "放不下院子") && contains(l, "14"));
    CHECK(small);
    // A one-storey 30 x 30 m mass suits it: no warning.
    ty::MassShape fits;
    fits.ok = true, fits.width = 30, fits.depth = 30, fits.height = 3.6;
    j = ty::judge(sh, fits);
    CHECK(!j.poor && j.en.empty() && j.storeys == 1);
    // The tulou on the 6 m plot: two storeys where it wants three to five.
    ty::MassShape plot;
    plot.ok = true, plot.width = 40, plot.depth = 40, plot.height = 6;
    j = ty::judge(styleOf("hakka-tulou"), plot);
    CHECK(j.poor && j.storeys == 2 && contains(j.en[0], "3-5 storeys") && contains(j.zh[0], "约 2 层"));
    // From geometry (a millimetre box) the same.
    const auto g = box(0, 0, 0, 30000, 18000, 12000);
    j = ty::judge(sh, {g}, 1000, 1);
    CHECK(j.poor && j.storeys == 4);
    const ty::MassShape ms = ty::shapeOf(*g, 1000, 1);
    CHECK(ms.ok && std::fabs(ms.width - 30) < 0.01 && std::fabs(ms.depth - 18) < 0.01 && std::fabs(ms.height - 12) < 0.01 && !ms.hasCourt);

    // The command (Keep is the default): built on the mass as it is, the warning in its answer.
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=beijing-siheyuan");
    CHECK(!s.run.active());
    CHECK(contains(s.said, "1 building"));
    CHECK(contains(s.said, "this mass is 12 m high, about 4 storeys"));
    const dn::Object* o = s.doc.find(m);
    CHECK(o && o->hidden && s.doc.layers()[size_t(o->layer)].name != af::kOriginalMassLayer);
    for (const auto& x : s.doc.objects()) CHECK(x.name != "Regrouped mass");
}

// Regroup on the 40 x 40 m plot: each type style laid out by its type, its type criteria passing.
TEST(arch65c_regroup_on_the_plot)
{
    for (const std::string& id : typeStyles()) {
        const pv::Tile t = pv::makeTile(id, "plot", "simple", false, nullptr, "regroup");
        if (!t.ok) std::printf("    %s: %s\n", id.c_str(), t.why.c_str());
        CHECK(t.ok);
        if (!t.ok) continue;
        bool said = false;
        for (const std::string& n : t.notes) said = said || contains(n, "regrouped:");
        CHECK(said);
        // The original mass drawn dashed as the step before.
        bool previous = false;
        for (const auto& o : t.request.steps.front().objects) previous = previous || o.role == "previous";
        CHECK(previous);
        std::string misses;
        int typeRows = 0;
        for (const auto& r : t.fit.rows) {
            if (!typeMeasure(r.measure)) continue;
            ++typeRows;
            if (!r.pass) misses += " " + r.measure + "=" + std::to_string(r.value) + (r.miss.empty() ? "" : " (" + r.miss + ")");
        }
        if (!misses.empty()) std::printf("    %s on the plot, type criteria missed:%s\n", id.c_str(), misses.c_str());
        CHECK(typeRows >= 1 && misses.empty());
    }
    // The types themselves, by their measures.
    auto on = [](const std::string& id, const std::string& mass = "plot") { return pv::makeTile(id, mass, "simple", false, nullptr, "regroup").building; };
    {
        const af::Building b = on("beijing-siheyuan");
        CHECK(measureOf(b, "storeys") == 1);
        CHECK(measureOf(b, "court_count") >= 1 && measureOf(b, "court_share") >= 0.25);
        CHECK(measureOf(b, "ring_plan") < 0.8);
        CHECK(measureOf(b, "eave_height") < 5);
    }
    {
        const af::Building b = on("hakka-tulou");
        CHECK(measureOf(b, "ring_plan") >= 0.85);  // round
        CHECK(measureOf(b, "court_count") == 1 && measureOf(b, "storeys") == 4);
    }
    {
        const af::Building b = on("weiwu");
        CHECK(measureOf(b, "ring_plan") < 0.8 && measureOf(b, "court_count") == 1 && measureOf(b, "storeys") >= 3);
    }
    {
        const af::Building b = on("roman-domus");
        CHECK(measureOf(b, "court_count") == 2 && measureOf(b, "court_gallery") >= 8 && measureOf(b, "storeys") == 1);
    }
    {
        const af::Building b = on("monastery-cloister");
        CHECK(measureOf(b, "court_count") == 1 && measureOf(b, "court_gallery") >= 8 && measureOf(b, "storeys") == 2);
    }
    {
        const af::Building b = on("huizhou");
        CHECK(measureOf(b, "court_count") >= 4 && measureOf(b, "court_depth") >= 0.8 && measureOf(b, "storeys") == 2);  // houses round sky-wells
    }
    {
        const af::Building b = on("shoin");
        CHECK(measureOf(b, "storeys") == 1 && measureOf(b, "columns") >= 8 && measureOf(b, "court_count") == 0);
    }
    // Siheyuan, Jiangnan and Lingnan no longer become towers on the tower mass.
    for (const char* id : {"beijing-siheyuan", "jiangnan", "lingnan"}) {
        const af::Building b = on(id, "tower");
        const double n = measureOf(b, "storeys");
        if (n > 2) std::printf("    %s on the tower: %g storeys\n", id, n);
        CHECK(n >= 1 && n <= 2);
    }
    // Keep leaves the tower a tower.
    CHECK(measureOf(pv::makeTile("beijing-siheyuan", "tower", "simple").building, "storeys") > 10);
}

// ArchStyle Typology=Regroup: new masses on the mass's layer, the original kept on its own layer; one Undo; the option
// remembered once it builds (not when cancelled).
TEST(arch65c_regroup_command_keeps_the_original_and_undoes_in_one_step)
{
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 40, 40, 6));
    const int layer0 = s.doc.find(m)->layer;
    const size_t before = s.doc.objects().size(), layersBefore = s.doc.layers().size();
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=hakka-tulou Typology=Regroup");
    CHECK(!s.run.active());
    CHECK(contains(s.said, "Typology=Regroup: a round ring"));
    CHECK(contains(s.said, "kept on the layer \"Original masses\""));
    const dn::Object* o = s.doc.find(m);
    CHECK(o != nullptr);  // never deleted
    CHECK(o && s.doc.layers()[size_t(o->layer)].name == af::kOriginalMassLayer && o->hidden);
    int regrouped = 0, pieces = 0;
    for (const auto& x : s.doc.objects()) {
        if (x.name == "Regrouped mass") {
            ++regrouped;
            CHECK(x.layer == layer0);
            const ON_Brep* b = ON_Brep::Cast(x.geometry.get());
            CHECK(b && b->IsSolid());
        }
        if (contains(x.name, "Building 1 /")) ++pieces;
    }
    if (!(regrouped == 1 && pieces > 10)) std::printf("    regrouped %d, pieces %d\n%s\n", regrouped, pieces, s.said.c_str());
    CHECK(regrouped == 1 && pieces > 10);
    // check style_fit on the document measures the new building on the regrouped mass, not on the original.
    std::vector<const dn::Object*> objs;
    for (const auto& x : s.doc.objects()) objs.push_back(&x);
    const auto blds = af::fromDocument(s.doc, objs);
    CHECK(blds.size() == 1);
    if (blds.size() == 1) {
        CHECK(blds[0].second.masses.size() == 1);
        CHECK(measureOf(blds[0].second, "ring_plan") >= 0.85);
    }
    // One Undo: the original back on its layer and shown, nothing else.
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == before);
    o = s.doc.find(m);
    CHECK(o && o->layer == layer0 && !o->hidden);
    CHECK(s.doc.layers().size() == layersBefore);
    // Remembered: the next run starts on Regroup ...
    s.doc.setSelection({});
    s.run.start("ArchStyle", "");
    bool shown = false;
    for (const auto& op : s.run.prompt().options) shown = shown || (op.name == "Typology" && op.value == "Regroup");
    CHECK(shown);
    // ... and a run cancelled after typing Keep does not write it back.
    s.run.typed("Typology=Keep");
    s.run.input(dn::Input::escape());
    s.run.start("ArchStyle", "");
    shown = false;
    for (const auto& op : s.run.prompt().options) shown = shown || (op.name == "Typology" && op.value == "Regroup");
    CHECK(shown);
    s.run.input(dn::Input::escape());
    // Set back to Keep by a run that builds (other tests start from the default).
    const dn::ObjectId k = s.doc.add(*box(100, 0, 0, 112, 9, 7));
    s.doc.setSelection({k});
    s.run.start("ArchStyle", "Style=modernist Typology=Keep");
    CHECK(!s.run.active());
    s.doc.setSelection({});
    s.run.start("ArchStyle", "");
    shown = false;
    for (const auto& op : s.run.prompt().options) shown = shown || (op.name == "Typology" && op.value == "Keep");
    CHECK(shown);
    s.run.input(dn::Input::escape());
}

// Regroup with a style that has no typology keeps the masses (and says so).
TEST(arch65c_regroup_without_a_typology_keeps_the_masses)
{
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=modernist Typology=Regroup");
    CHECK(!s.run.active());
    CHECK(contains(s.said, "has no typology layer: the masses are kept as they are"));
    const dn::Object* o = s.doc.find(m);
    CHECK(o && s.doc.layers()[size_t(o->layer)].name != af::kOriginalMassLayer);
    s.run.start("ArchStyle", "Style=modernist Typology=Keep");  // the default back for other tests
    s.run.input(dn::Input::escape());
    const dn::ObjectId k = s.doc.add(*box(100, 0, 0, 112, 9, 7));
    s.doc.setSelection({k});
    s.run.start("ArchStyle", "Style=modernist Typology=Keep");
    CHECK(!s.run.active());
}

// The type's measures on hand-built pieces: two roof rings round two courts, columns at one court's edge.
TEST(arch65c_measures_on_hand_geometry)
{
    af::Building b;
    b.masses = {box(0, 0, 0, 30, 14, 4)};
    b.metre = 1, b.tol = 0.001;
    auto add = [&](const char* part, const Geo& g) {
        af::Part p;
        p.geometry = g;
        p.part = part;
        b.parts.push_back(p);
    };
    // A flat roof slab at 4 m over the whole but two courts (2..12 x 2..12 and 16..28 x 4..10): four strips around each.
    for (const auto& r : std::vector<std::array<double, 4>>{{0, 0, 30, 2}, {0, 12, 30, 14}, {0, 2, 2, 12}, {12, 2, 16, 12}, {28, 2, 30, 12}, {16, 2, 28, 4}, {16, 10, 28, 12}})
        add("roof", box(r[0], r[1], 4, r[2], r[3], 4.3));
    add("slab", box(0, 0, 0, 30, 14, 0.3));
    // Walls under the roof (enclosing, 4 m high).
    add("wall", box(0, 0, 0.3, 30, 0.3, 4));
    // Six columns 0.4 m across standing at the first court's south edge (y 2..2.4), one far from any court.
    for (int i = 0; i < 6; ++i) add("wall", box(3 + 1.5 * i, 2.1, 0.3, 3.4 + 1.5 * i, 2.5, 3.6));
    add("wall", box(-5, -5, 0.3, -4.6, -4.6, 3.6));
    bool ok = false;
    CHECK(measureOf(b, "court_count", &ok) == 2 && ok);
    CHECK(measureOf(b, "court_gallery", &ok) == 6 && ok);
    const double eave = measureOf(b, "eave_height", &ok);
    CHECK(ok && std::fabs(eave - 4.3) < 0.05);  // the roof's upward faces start at its top (flat)
    // The largest court is 10 x 10 m: 4.3 / 10.
    const double depth = measureOf(b, "court_depth", &ok);
    CHECK(ok && std::fabs(depth - 0.43) < 0.05);
    const double ring = measureOf(b, "ring_plan", &ok);
    CHECK(ok && ring > 0.3 && ring < 0.7);  // a long rectangle: far from round
    // No court: ring_plan 0, court_depth not measured.
    af::Building solid;
    solid.masses = {box(0, 0, 0, 10, 10, 4)};
    solid.metre = 1, solid.tol = 0.001;
    af::Part roof;
    roof.geometry = box(0, 0, 4, 10, 10, 4.3);
    roof.part = "roof";
    solid.parts.push_back(roof);
    CHECK(measureOf(solid, "ring_plan", &ok) == 0 && ok);
    CHECK(measureOf(solid, "court_count", &ok) == 0 && ok);
    measureOf(solid, "court_depth", &ok);
    CHECK(!ok);
}

// DNURBS_65C_PRINT=1: every type style's measures under Regroup on the five test masses (for tuning; prints only).
TEST(arch65c_print_measures)
{
    const char* on = std::getenv("DNURBS_65C_PRINT");
    if (!on || !*on) return;
    for (const std::string& id : typeStyles())
        for (const std::string& mass : pv::massNames()) {
            const pv::Tile t = pv::makeTile(id, mass, "simple", false, nullptr, "regroup");
            std::printf("%s %s ok=%d %s\n", id.c_str(), mass.c_str(), t.ok ? 1 : 0, t.why.c_str());
            for (const auto& n : t.notes) std::printf("   note %s\n", n.c_str());
            for (const auto& [n, v] : af::measureAll(t.building))
                if (typeMeasure(n) || n == "columns" || n == "window_ratio") std::printf("   %s=%.3f", n.c_str(), v);
            std::printf("\n");
        }
}

// 2026-12-23: ArchStyle hides the mass it builds on, and check style_fit with no ids reads only what shows. Without the
// mass, "walls running past the mass" read the pieces' own box and was 0 for every style (Tadao Ando failed his own
// criterion right after being built). The hidden solid under the building is taken as its mass.
TEST(arch_fit_the_hidden_mass_under_a_building_is_its_mass)
{
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
    const dn::ObjectId far = s.doc.add(*box(200, 0, 0, 30, 18, 12));    // hidden too, but somewhere else
    const dn::ObjectId small = s.doc.add(*box(10, 5, 0, 2, 2, 2));      // hidden, inside, far smaller than the building
    s.doc.setState(far, true, false);
    s.doc.setState(small, true, false);
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=tadao-ando");
    CHECK(!s.run.active());
    CHECK(s.doc.find(m) && s.doc.find(m)->hidden);
    std::vector<const dn::Object*> shown;  // as check does with no ids
    for (const auto& x : s.doc.objects())
        if (x.geometry && !x.hidden) shown.push_back(&x);
    const auto blds = af::fromDocument(s.doc, shown);
    CHECK(blds.size() == 1);
    if (blds.size() == 1) {
        CHECK(blds[0].second.masses.size() == 1);
        CHECK(blds[0].second.masses.size() == 1 && blds[0].second.masses[0] == s.doc.find(m)->geometry);
        const double beyond = measureOf(blds[0].second, "wall_beyond_mass");
        std::printf("    wall_beyond_mass %.2f\n", beyond);
        CHECK(beyond >= 1);
    }
    // A mass that shows is still the one taken (nothing hidden is added to it).
    s.doc.setState(m, false, false);
    shown.clear();
    for (const auto& x : s.doc.objects())
        if (x.geometry && !x.hidden) shown.push_back(&x);
    const auto again = af::fromDocument(s.doc, shown);
    CHECK(again.size() == 1 && again[0].second.masses.size() == 1);
}

// 2026-12-23: every one of the 222 styles built on one slab and each piece checked as check valid does. The Gothic
// styles' gable wall (pointed windows cut through it) was closed but inside out: a negative volume, so Booleans, weight
// and printing went wrong on it. Every closed piece of a building is now turned outward when the building is made.
// 2026-12-26: zaha-hadid-early is in the list too. Its wall was good; the check's search for the nearest point of an edge
// went wrong at the edge's corners (cmath_1b_closest_point_at_kinks). Deconstructivism's failed the same way at some sizes.
TEST(arch_style_every_piece_is_valid_and_faces_out)
{
    for (const char* style : {"gothic", "gothic-high", "gothic-flamboyant", "deconstructivism", "le-corbusier", "zaha-hadid-early"}) {
        Session s;
        const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
        s.doc.setSelection({m});
        s.run.start("ArchStyle", std::string("Style=") + style);
        CHECK(!s.run.active());
        int pieces = 0, invalid = 0, inward = 0;
        for (const auto& x : s.doc.objects()) {
            const ON_Brep* b = x.geometry ? ON_Brep::Cast(x.geometry.get()) : nullptr;
            if (!b || x.id == m) continue;
            ++pieces;
            // As check valid judges it: openNURBS's own test, then every edge against the faces it bounds.
            const dn::CheckResult cr = dn::checkGeometry(*b, s.doc.absoluteTolerance());
            if (!cr.valid) {
                ++invalid;
                std::printf("    %s: %s: %.300s\n", style, x.name.c_str(), cr.summary.c_str());
            } else if (b->IsSolid() && dn::signedSolidVolume(*b) < 0) {
                ++inward;
                std::printf("    %s: %s is inside out\n", style, x.name.c_str());
            }
        }
        std::printf("    %s: %d pieces, %d not valid, %d inside out\n", style, pieces, invalid, inward);
        CHECK(pieces > 10);
        CHECK(invalid == 0);
        CHECK(inward == 0);
    }
}

// 2026-12-23: list_faces on a Huizhou roof (one polysurface of 14,232 faces: every tile a face) did not come back in
// three minutes, at full CPU. The outward normal of each face asked the whole brep whether it is a solid, which walks
// every edge: 14,232 faces times 32,040 edges (recognizeFeatures alone 196 s). Now the solid's mark is looked at first
// (markedInward): 196 s to 4.7 s, measured on a machine busy with other builds. The limit here is 30 s, far above
// the time it takes and far below what it took, so a busy machine does not fail it.
TEST(arch_style_a_tiled_roof_is_listed_in_time)
{
    Session s;
    const dn::ObjectId m = s.doc.add(*box(0, 0, 0, 30, 18, 12));
    s.doc.setSelection({m});
    s.run.start("ArchStyle", "Style=huizhou");
    const dn::Object* big = nullptr;
    int most = 0;
    for (const auto& x : s.doc.objects())
        if (const ON_Brep* b = x.geometry ? ON_Brep::Cast(x.geometry.get()) : nullptr; b && b->m_F.Count() > most) most = b->m_F.Count(), big = &x;
    CHECK(big != nullptr);
    if (!big) return;
    const ON_Brep& b = *ON_Brep::Cast(big->geometry.get());
    std::printf("    the largest piece: %s, %d faces, %d edges\n", big->name.c_str(), b.m_F.Count(), b.m_E.Count());
    auto timed = [](const char* what, const std::function<void()>& f) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    %-22s %.2f s\n", what, sec);
        std::fflush(stdout);
        return sec;
    };
    const double tol = s.doc.absoluteTolerance();
    timed("recognizeFeatures", [&] { dn::recognizeFeatures(b, tol); });
    timed("brepWhereCache", [&] { dn::brepWhereCache(b, true, tol); });
    timed("partNamesOf", [&] { dn::partNamesOf(*big, tol); });
    const double all = timed("listFaces (20 rows)", [&] { dn::listFaces(s.doc, *big, 0, 20); });
    CHECK(all < 30);
}

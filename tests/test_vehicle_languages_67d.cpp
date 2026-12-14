// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67D (docs/commands/batch67_vehicles.md "67D"): two 67B faults fixed (a closed car keeps its roof over the cabin;
// the locomotive's body is a closed solid facing out), and the vehicle form-language library: the languages in the
// shared format (kind=vehicle), their signature moves on the shared move executor changing the package's numbers and
// parts before the body is built, each move's own measurable check, each language passing its criteria on its test
// categories while its close relatives fail at least one, the Vehicle command's Language= with history.
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <algorithm>
#include <cctype>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/HardSurface.h"
#include "core/History.h"
#include "core/ModelCheck.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace vh = dn::vehicle;

namespace {

vh::Package make(const std::string& id, std::map<std::string, double> values = {}, const std::string& language = {})
{
    vh::Params p;
    p.category = id;
    p.values = std::move(values);
    p.language = language;
    vh::Package pk;
    std::string why;
    const bool ok = vh::build(p, pk, why);
    if (!ok) std::printf("  %s %s not made: %s\n", id.c_str(), language.c_str(), why.c_str());
    CHECK(ok);
    return pk;
}

const ON_Brep* shellNamed(const vh::Package& pk, const std::string& name)
{
    for (const auto& p : pk.parts)
        if (p.role == "shell" && p.name == name) return ON_Brep::Cast(p.geometry.get());
    return nullptr;
}

// The body's top at (x, y): a ray straight down from above meets it first (a trimmed face: a cut-open cockpit has no top
// there, the ray goes on to what is below).
double topAt(const ON_Brep& b, double x, double y)
{
    const double t = dn::rayToBrep(b, ON_3dPoint(x, y, 20), ON_3dVector(0, 0, -1), 40);
    return t < 0 ? -1e9 : 20 - t;
}

}  // namespace

TEST(vehicle67d_closed_cars_keep_their_roof)
{
    // 67B fault: the van's top line came down to its deck behind the rear axle, so the cabin showed like a convertible's.
    // Every closed car: the body's top over the cabin (between the windscreen's top and the roof's end) is the roof.
    for (const std::string id : {"sedan", "hatchback", "fastback", "suv", "sports-car", "pickup", "van"}) {
        const vh::Package pk = make(id);
        const ON_Brep* body = shellNamed(pk, "body");
        CHECK(body != nullptr);
        if (!body) continue;
        CHECK(body->IsSolid());
        const double fa = pk.n("wheelbase"), rf = fa - pk.n("roof_front"), rr = fa - pk.n("roof_rear");
        const double a = std::max(rr, -pk.n("rear_overhang") + 0.15) + 0.15, b = rf - 0.05;
        // At several places along the cabin the top stands at the roof (within the crown's easing).
        for (int k = 0; k <= 4; ++k) {
            const double x = a + (b - a) * k / 4.0;
            double top = std::max(topAt(*body, x, 0.0), topAt(*body, x, 0.2));
            // Card 67F: the roof is the greenhouse's (its own surface on the belt).
            if (const ON_Brep* gh = shellNamed(pk, "greenhouse")) top = std::max({top, topAt(*gh, x, 0.0), topAt(*gh, x, 0.2)});
            if (top < pk.n("roof") - 0.12) std::printf("  %s: top %.3f at x %.2f, roof %.3f\n", id.c_str(), top, x, pk.n("roof"));
            CHECK(top > pk.n("roof") - 0.12);
        }
        // The people sit under it.
        for (const auto& per : pk.people) CHECK(per.head.z < pk.n("roof"));
    }
}

TEST(vehicle67d_locomotive_body_is_closed)
{
    // 67B fault: the locomotive's body drew see-through. Its shell is one closed solid whose normals point out.
    const vh::Package pk = make("locomotive");
    const ON_Brep* body = shellNamed(pk, "body");
    CHECK(body != nullptr);
    if (!body) return;
    CHECK(body->IsValid());
    CHECK(body->IsSolid());
    CHECK(body->SolidOrientation() > 0);
    // Each face's surface's own normal points away from the body's middle (a drawing that reads the surface's normal and
    // culls back faces shows the near side), and no face is marked reversed.
    const ON_BoundingBox bb = body->BoundingBox();
    const ON_3dPoint mid = bb.Center();
    int out = 0, in = 0;
    for (int fi = 0; fi < body->m_F.Count(); ++fi) {
        const ON_BrepFace& f = body->m_F[fi];
        CHECK(!f.m_bRev);
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        for (double a : {0.3, 0.5, 0.7})
            for (double c : {0.2, 0.45, 0.7, 0.9}) {
                ON_3dPoint q;
                ON_3dVector n;
                if (!s->EvNormal(du.ParameterAt(a), dv.ParameterAt(c), q, n)) continue;
                ((q - mid) * n > 0 ? out : in) += 1;
            }
    }
    std::printf("  locomotive normals out %d, in %d\n", out, in);
    CHECK(out > 3 * in);
}

TEST(vehicle67d_library)
{
    // The categories are still the 24 (the languages share the library, kind=vehicle).
    CHECK(vh::ids().size() == 24);
    CHECK(dn::style::libraryOf("vehicle") == &vh::library());
    const auto ids = vh::languageIds();
    CHECK(ids.size() == 16);
    for (const char* want : {"streamline", "tailfin", "wedge", "biodesign", "hard-edge", "electric-minimal", "italian-coachbuilt", "german-functional",
                             "japanese", "american-muscle", "piston-era", "early-jet", "composite-era", "classic-runabout", "offshore", "contemporary-boat"})
        CHECK(std::find(ids.begin(), ids.end(), want) != ids.end());
    // Names in either language and aliases find a language, not a category; a category's name finds no language.
    CHECK(vh::languageOf("楔形") == "wedge" && vh::languageOf("Streamline") == "streamline" && vh::languageOf("muscle car") == "american-muscle");
    CHECK(vh::idOf("wedge").empty() && vh::languageOf("sedan").empty());
    std::set<std::string> measures;
    for (const auto& [n, w] : vh::measureNames()) measures.insert(n);
    // Brands and models are not written anywhere (a few that could slip in).
    const char* brands[] = {"ferrari", "porsche", "lamborghini", "tesla", "cadillac", "mustang", "camaro", "corvette", "boeing", "airbus", "cessna", "riva",
                            "chris-craft", "pininfarina", "bertone", "italdesign", "zagato", "bmw", "mercedes", "volkswagen", "toyota", "honda", "mazda", "nissan",
                            "citroen", "chrysler", "chevrolet", "ford", "audi", "lexus", "kodo"};
    for (const std::string& id : ids) {
        dn::style::Json w;
        std::string why;
        CHECK(vh::library().resolve(id, w, why));
        CHECK(vh::library().validate(*vh::library().written(id)).empty());
        const dn::style::Json* a = w.get("about");
        const dn::style::Json* l = w.get("language");
        CHECK(a && l);
        if (!a || !l) continue;
        CHECK(a->str("family") == "language" && !a->str("name_zh").empty() && !a->str("period").empty() && !a->str("region").empty());
        CHECK(a->get("principles") && a->get("principles")->items.size() >= 2 && a->get("principles_zh")->items.size() == a->get("principles")->items.size());
        CHECK(a->get("differs_from") && !a->get("differs_from")->items.empty() && a->get("differs_from_zh")->items.size() == a->get("differs_from")->items.size());
        for (const auto& r : a->get("references")->items) CHECK(r.s.find("reference only") != std::string::npos);
        // Its moves are known, its tests among the categories it applies to, its signature among its moves.
        bool sig = false;
        for (const auto& m : l->get("moves")->items) {
            CHECK(vh::languageMove(m.str("move")) != nullptr);
            sig = sig || m.str("move") == l->str("signature");
        }
        CHECK(sig);
        const auto applies = vh::languageApplies(id);
        for (const std::string& t : vh::languageTests(id)) CHECK(std::find(applies.begin(), applies.end(), t) != applies.end());
        const auto& crit = w.get("recognition")->get("criteria")->items;
        CHECK(crit.size() >= 3 && crit.size() <= 5);
        for (const auto& c : crit) CHECK(measures.count(c.str("measure")) == 1);
        // No brand in the written text.
        std::string text = vh::library().libraryText(id);
        for (char& ch : text) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        for (const char* b : brands)
            if (text.find(b) != std::string::npos) {
                std::printf("  %s mentions %s\n", id.c_str(), b);
                CHECK(false);
            }
    }
    // Groups of close relatives for the blind test.
    CHECK(vh::languageGroupMembers("car-angular").size() == 3 && vh::languageGroupMembers("car-regions").size() == 4 &&
          vh::languageGroupMembers("car-round").size() == 3 && vh::languageGroupMembers("boat-period").size() == 3);
    CHECK(vh::languageText("wedge").find("signature: wedge") != std::string::npos);
}

TEST(vehicle67d_moves_on_the_executor_each_with_its_check)
{
    // About thirty car moves and the aircraft's and boats' periods' moves, each on the shared executor as vehicle:<name>,
    // each changing its measure by its check on its test category (the move alone; the package made again from the
    // numbers it changed).
    vh::ensureLanguageMoves();
    const auto& moves = vh::languageMoves();
    int cars = 0;
    for (const auto& mv : moves) cars += mv.family == "car";
    CHECK(cars >= 30 && moves.size() >= 44);
    std::map<std::string, vh::Package> base;
    for (const auto& mv : moves) {
        CHECK(dn::form::moveKind(std::string(vh::kMovePrefix) + mv.name) != nullptr);
        CHECK(!mv.what.empty() && !mv.whatZh.empty() && !mv.measure.empty());
        vh::Params p;
        p.category = mv.test;
        if (!base.count(mv.test)) base[mv.test] = make(mv.test);
        const vh::Package& a = base[mv.test];
        std::map<std::string, double> num = a.num, pv;
        std::string why;
        CHECK(vh::applyMove(mv.name, 1, 0, p, a.family, num, pv, why));
        vh::Params q = p;
        for (const auto& [k, v] : num)
            if (!a.num.count(k) || std::fabs(a.num.at(k) - v) > 1e-12) q.values[k] = v;
        q.values.erase("length");
        q.partValues = pv;
        vh::Package b;
        CHECK(vh::build(q, b, why));
        const auto ma = vh::measure(a), mb = vh::measure(b);
        CHECK(ma.count(mv.measure) && mb.count(mv.measure));
        if (!ma.count(mv.measure) || !mb.count(mv.measure)) continue;
        const double d = mb.at(mv.measure) - ma.at(mv.measure);
        const bool ok = mv.change > 0 ? d >= mv.change - 1e-9 : d <= mv.change + 1e-9;
        if (!ok) std::printf("  %s: %s changed %.4f, needs %.4f\n", mv.name.c_str(), mv.measure.c_str(), d, mv.change);
        CHECK(ok);
    }
    // A move on the wrong family is refused with why.
    std::map<std::string, double> num = base["sedan"].num, pv;
    std::string why;
    vh::Params p;
    p.category = "sedan";
    CHECK(!vh::applyMove("deep_v", 1, 0, p, "car", num, pv, why) && why.find("boats") != std::string::npos);
    CHECK(!vh::applyMove("no-such", 1, 0, p, "car", num, pv, why));
}

TEST(vehicle67d_each_language_fits_and_its_relatives_do_not)
{
    // Each language on each of its test categories passes all its criteria; on the same package every close relative
    // in its group fails at least one of its own. Each body stays a closed solid.
    int own = 0, crossed = 0;
    for (const std::string& g : vh::languageGroups())
        for (const std::string& id : vh::languageGroupMembers(g))
            for (const std::string& c : vh::languageTests(id)) {
                const vh::Package pk = make(c, {}, id);
                CHECK(pk.language == id);
                const auto f = vh::fitId(pk, id);
                if (f.passed != f.total()) std::printf("  %s on %s:\n%s\n", id.c_str(), c.c_str(), f.text().c_str());
                CHECK(f.total() >= 3 && f.passed == f.total());
                ++own;
                for (const std::string& other : vh::languageGroupMembers(g)) {
                    if (other == id) continue;
                    const auto o = vh::fitId(pk, other);
                    if (o.passed == o.total()) std::printf("  %s on %s also passes %s\n", id.c_str(), c.c_str(), other.c_str());
                    CHECK(o.passed < o.total());
                    ++crossed;
                }
                for (const auto& part : pk.parts)
                    if (part.role == "shell")
                        if (const ON_Brep* b = ON_Brep::Cast(part.geometry.get())) CHECK(b->IsValid() && b->IsSolid());
            }
    std::printf("  %d own fits, %d relative crossings\n", own, crossed);
    CHECK(own >= 24 && crossed >= 30);
}

TEST(vehicle67d_given_values_kept_parts_and_refusals)
{
    // The language moves only what the user did not give; the parts' values it chooses sit under the user's.
    const vh::Package plain = make("sedan");
    const vh::Package wedge = make("sedan", {{"nose", 0.66}}, "wedge");
    CHECK(std::fabs(wedge.n("nose") - 0.66) < 1e-9);
    CHECK(wedge.n("deck") > plain.n("deck") + 0.1);
    CHECK(wedge.languageMoved.count("deck") == 1 && wedge.languageMoved.count("nose") == 0);
    bool kept = false;
    for (const std::string& n : wedge.notes) kept = kept || n.find("nose kept at the value given") != std::string::npos;
    CHECK(kept);
    vh::Params p;
    p.category = "sedan";
    p.language = "electric-minimal";
    p.partValues["lamp.shape"] = 1;  // round, the user's
    vh::Package e;
    std::string why;
    CHECK(vh::build(p, e, why));
    CHECK(e.fittedShapes["headlamps"] == "round");
    CHECK(vh::measure(e).at("grille_open") == 0);  // the language's closed grille stays
    // A dragged wheelbase keeps the language (the moves run again on the new numbers).
    const vh::Package longer = make("sedan", {{"wheelbase", 3.02}}, "tailfin");
    CHECK(std::fabs(longer.n("wheelbase") - 3.02) < 1e-9 && vh::fitId(longer, "tailfin").passed == vh::fitId(longer, "tailfin").total());
    // Refused: a language for another family, an unknown one.
    p = vh::Params();
    p.category = "cargo-ship";
    p.language = "wedge";
    CHECK(!vh::build(p, e, why) && why.find("not a cargo-ship") != std::string::npos);
    p.language = "no-such-language";
    CHECK(!vh::build(p, e, why) && why.find("no form language") != std::string::npos);
    // The params carry the language (the model's user text, the history).
    p = vh::Params();
    p.category = "sedan";
    p.language = "wedge";
    vh::Params back;
    CHECK(vh::paramsFromJson(vh::paramsJson(p), back) && back.language == "wedge");
    CHECK(vh::paramsText(p).find("Language=wedge") != std::string::npos);
}

TEST(vehicle67d_command_language_history_and_check)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("Vehicle", "Type=sedan Language=tailfin");
    CHECK(said.find("form language tailfin") != std::string::npos && said.find("style_fit tailfin") != std::string::npos);
    auto roleCount = [&](const std::string& role, const std::string& namePrefix) {
        int n = 0;
        for (const dn::Object& o : doc.objects()) {
            std::string r, nm;
            for (const auto& [k, v] : o.userStrings) {
                if (k == vh::kRoleKey) r = v;
                if (k == vh::kPartKey) nm = v;
            }
            n += r == role && nm.rfind(namePrefix, 0) == 0;
        }
        return n;
    };
    CHECK(roleCount("shell", "tailfin") == 2 && roleCount("trim", "trim line") == 2);
    // check style_fit kind=vehicle style=tailfin on the model passes; style=streamline does not.
    dn::CheckRequest q;
    q.checks = {"style_fit"};
    q.style = "tailfin";
    q.styleKind = "vehicle";
    dn::Info r = dn::runChecks(doc, q);
    CHECK(r.get("pass") && r.get("pass")->flag);
    if (!(r.get("pass") && r.get("pass")->flag)) std::printf("%s\n", r.json().c_str());
    q.style = "streamline";
    dn::Info r2 = dn::runChecks(doc, q);
    CHECK(r2.get("pass") && !r2.get("pass")->flag);
    // set_history_value: the wheelbase dragged, the fins come back on the longer car.
    dn::ObjectId body = 0;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == vh::kPartKey && v == "body" && !o.hidden) body = o.id;
    std::string why;
    doc.beginUndo("drag");
    const int n = dn::setHistoryValue(doc, body, "wheelbase", 3020, &why);
    doc.endUndo();
    if (!n) std::printf("  set_history_value: %s\n", why.c_str());
    CHECK(n > 0);
    CHECK(roleCount("shell", "tailfin") == 2);
    dn::Info r3 = dn::runChecks(doc, q = [&] {
        dn::CheckRequest x;
        x.checks = {"style_fit"};
        x.style = "tailfin";
        x.styleKind = "vehicle";
        return x;
    }());
    CHECK(r3.get("pass") && r3.get("pass")->flag);
    // VehicleStyle on the selected package: made again as a wedge, in place, one undo step.
    std::vector<dn::ObjectId> sel;
    for (const dn::Object& o : doc.objects())
        if (!o.hidden) sel.push_back(o.id);
    doc.setSelection(sel);
    said.clear();
    run.start("VehicleStyle", "Language=wedge");
    CHECK(said.find("made again") != std::string::npos && said.find("form language wedge") != std::string::npos);
    CHECK(roleCount("shell", "tailfin") == 0);
    dn::CheckRequest qw;
    qw.checks = {"style_fit"};
    qw.style = "wedge";
    qw.styleKind = "vehicle";
    dn::Info rw = dn::runChecks(doc, qw);
    CHECK(rw.get("pass") && rw.get("pass")->flag);
    // Nothing selected: the language's first test category.
    doc.setSelection({});
    said.clear();
    run.start("VehicleStyle", "Language=offshore");
    CHECK(said.find("Speedboat") != std::string::npos && said.find("form language offshore") != std::string::npos);
    // Lists and describe.
    said.clear();
    run.start("Vehicle", "Language=List");
    CHECK(said.find("american-muscle") != std::string::npos && said.find("car-angular") != std::string::npos);
    said.clear();
    run.start("Vehicle", "Language=moves");
    CHECK(said.find("kamm_tail") != std::string::npos && said.find("winglets") != std::string::npos && said.find("planking") != std::string::npos);
    said.clear();
    run.start("Vehicle", "Describe=japanese");
    CHECK(said.find("floating_roof") != std::string::npos && said.find("reference only") != std::string::npos);
    said.clear();
    run.start("Vehicle", "Type=sedan Language=nonesuch");
    CHECK(said.find("no form language") != std::string::npos);
}

TEST(vehicle67d_node_language)
{
    using dn::nodes::Value;
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const auto id = g.add("vehicle.package");
    g.setValue(id, "Type", {Value::text("airliner")});
    g.setValue(id, "Language", {Value::text("composite-era")});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    const auto* s = g.state(id);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    if (s && s->outputs.size() == 12) {
        const std::string* fit = s->outputs[11].empty() ? nullptr : s->outputs[11].front().asText();
        CHECK(fit && fit->find("style_fit composite-era") != std::string::npos);
    }
}

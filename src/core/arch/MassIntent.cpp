// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI"): intent op=mass. A curved or non-orthogonal mass
// as it is said (MassPhrase.h), or as 59A operations (ops=) and a 59D form (form=), made on footprints (MassForm's
// geometry, core/arch/MassForm.h); and "make this mass a building" (card 59C's BuildingFromMass, MassBuilding.h).
// The arguments win over the words. A choice the words leave open is asked back with candidates; nothing is guessed.
// Lengths in the model's units. Our own code.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/ModelCheck.h"  // card 59G: the curved check's summary in the answer
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "core/arch/DesignFlow.h"  // card 74C1
#include "core/arch/MassBuilding.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"
#include "core/arch/MassPhrase.h"

namespace dn::arch::intent {

namespace {

using json::Value;
namespace ms = dn::arch::mass;

std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

std::string join(const std::vector<std::string>& v, const char* sep)
{
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}

bool isFootprint(const Object& o)
{
    if (!o.geometry || isArch(o)) return false;
    const ON_Geometry* g = o.geometry.get();
    if (const ON_Curve* c = ON_Curve::Cast(g)) return c->IsClosed();
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b->IsSolid();
    return ON_Extrusion::Cast(g) != nullptr;
}

// Ids from host= (one or a list; ids or names).
bool idsOf(const Document& doc, const Value* v, std::vector<ObjectId>& out, std::string& why)
{
    if (!v) return true;
    std::vector<Value> items = v->isArray() ? v->items : std::vector<Value>{*v};
    for (const Value& x : items) {
        const ObjectId id = resolve(doc, x, &why);
        if (!id) return false;
        out.push_back(id);
    }
    return true;
}

// Card 59G: check curved's items in one line each, in the answer (scoring 59E-2's clients checked after every intent;
// the answer now already says what the check would).
void curvedSummary(const Document& doc, const std::vector<ObjectId>& masses, Answer& a)
{
    if (masses.empty()) return;
    CheckRequest q;
    q.ids = masses;
    q.checks = {"curved"};
    const Info r = runChecks(doc, q);
    const Info* rs = r.get("results");
    if (!rs || rs->list.empty()) return;
    std::map<std::string, std::pair<int, int>> tally;  // item -> passed, failed
    std::map<std::string, std::string> firstFail, firstPass;
    std::vector<std::string> order;
    for (const Info& x : rs->list) {
        const Info* it = x.get("item");
        const Info* ps = x.get("pass");
        const Info* sm = x.get("summary");
        if (!it) continue;
        const std::string item = it->text;
        if (!tally.count(item)) order.push_back(item);
        const bool pass = ps && ps->flag;
        (pass ? tally[item].first : tally[item].second)++;
        std::string s = sm ? sm->text : std::string();
        if (s.size() > 170) s = s.substr(0, 167) + "...";
        auto& keep = pass ? firstPass[item] : firstFail[item];
        if (keep.empty()) keep = s;
    }
    std::string line = "check curved (already run):";
    for (const std::string& item : order) {
        const auto [p, f] = tally[item];
        line += "\n  - " + item + (f ? ": FAIL" : ": pass") + (p + f > 1 ? " (" + std::to_string(p) + " of " + std::to_string(p + f) + " pass)" : std::string()) + ": " +
                (f ? firstFail[item] : firstPass[item]);
    }
    a.lines.push_back(line);
}

}  // namespace

void massOp(Document& doc, const Value& args, Answer& a)
{
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const std::string said = args.str("say");
    ms::say::Reading R = said.empty() ? ms::say::Reading{} : ms::say::read(said, M);
    // The arguments win over the words.
    std::string opsText = join(R.ops, "; "), formText = R.form;
    if (const Value* v = args.get("ops")) opsText = v->isString() ? v->s : json::write(*v);
    if (const Value* v = args.get("form")) formText = v->isString() ? v->s : json::write(*v);
    bool building = R.building;
    if (const Value* v = args.get("building"); v && v->isBool()) building = v->b;
    std::string style = R.style, function = R.function;
    if (const Value* v = args.get("style"); v && v->isString()) style = v->s;
    if (const Value* v = args.get("function"); v && v->isString()) function = v->s;
    const bool resolved = args.get("ops") || args.get("form");
    if (!R.ask.empty() && !resolved) {
        a.error = "ask: " + R.ask + "\n  candidates (call again with one of them, beside the rest):";
        for (const auto& c : R.candidates) a.error += "\n  - " + c;
        if (!R.read.empty()) a.error += "\n  read so far: " + join(R.read, "; ");
        a.error += "\n(Nothing was made: say it more exactly and call again.)";
        return;
    }
    // Card 61D (MassSculpture.cpp): a form language said (a sculptor's manner, a pavilion of it), or form_style= given.
    if (!resolved && sculptureMass(doc, args, R, a)) return;
    // Card 74C1: an existing building in the words ("老厂房改造", "an old warehouse"): the masses tagged existing (built in
    // an existing manner; the new parts beside or on them follow the style), the relation said on them.
    std::string oldRelation, oldFinish;
    const bool saysOld = !said.empty() && dn::arch::design_flow::saysExisting(said, &oldRelation, &oldFinish);
    auto tagOld = [&](const std::vector<ObjectId>& ids) {
        for (ObjectId id : ids)
            if (const Object* o = doc.find(id)) {
                std::vector<std::string> t = o->tags;
                for (const std::string& x : {std::string("existing"), "relation:" + oldRelation})
                    if (std::find(t.begin(), t.end(), x) == t.end()) t.push_back(x);
                doc.setObjectTags(id, t);
            }
        if (!ids.empty())
            a.lines.push_back("old and new: " + std::to_string(ids.size()) + (ids.size() == 1 ? " mass" : " masses") + " tagged existing (" + oldFinish +
                              ", built in an existing manner by ArchStyle and apply_move; relation " + oldRelation +
                              "): make the new part as its own mass tagged new (name_object add_tags=[\"new\"]) and run ArchStyle on both");
    };
    if (saysOld && R.empty() && !resolved && !args.get("building")) {
        std::vector<ObjectId> hs, given;
        std::string hw;
        if (!idsOf(doc, args.get("host"), given, hw)) return void(a.error = "host: " + hw);
        for (ObjectId id : given)
            if (const Object* o = doc.find(id); o && massbuilding::isMass(*o)) hs.push_back(id);
        if (hs.empty())
            for (ObjectId id : doc.selected())
                if (const Object* o = doc.find(id); o && massbuilding::isMass(*o)) hs.push_back(id);
        if (hs.empty()) {
            a.error = "\"" + said + "\" names an existing building: give host= (its mass) to tag it existing, or say its size and form too. Nothing was made.";
            return;
        }
        tagOld(hs);
        return;
    }
    if (!said.empty() && R.empty() && !resolved && !args.get("building")) {
        a.error = "nothing in \"" + said + "\" was read as a mass operation, a form or a building. Say it like:\n  - " + join(ms::say::examples(), "\n  - ") +
                  "\nor give ops= (59A: \"twist 30; lean 10 toward=N\") and form= (59D: \"flow swell=0.15\"). Nothing was made.";
        return;
    }
    if (said.empty() && !resolved && !building) {
        a.error = "give say= (\"a tower twisted 30 degrees\", \"扭转 30 度的塔\"), or ops= / form=, or building=true. Nothing was made.";
        return;
    }
    if (!R.read.empty()) a.lines.push_back("read: " + join(R.read, "; "));
    for (const auto& n : R.notes) a.notes.push_back(n);

    std::vector<ObjectId> hosts;
    std::string why;
    if (!idsOf(doc, args.get("host"), hosts, why)) return void(a.error = "host: " + why);
    std::vector<ObjectId> masses;  // what the building goes on
    double massStoreyH = 0;        // the storeys said over the height said: the building's storey height too
    double sizeHeight = 0;         // size=[w, d, h]'s height
    const bool makeMass = !opsText.empty() || !formText.empty();
    if (makeMass) {
        std::vector<ms::Op> ops;
        if (!ms::parseOps(opsText, M, ops, why)) return void(a.error = "ops \"" + opsText + "\": " + why);
        ms::FormSpec form;
        if (!ms::parseFlowForm(formText, M, form, why)) return void(a.error = "form \"" + formText + "\": " + why);
        // Footprints: host=, else the selected ones, else size= (or the words' size) at at=.
        std::vector<ObjectId> feet;
        for (ObjectId id : hosts)
            if (const Object* o = doc.find(id); o && isFootprint(*o)) feet.push_back(id);
            else return void(a.error = "host " + std::to_string(id) + " is not a footprint (a closed curve or a closed solid)");
        if (feet.empty() && !args.get("size"))
            for (ObjectId id : doc.selected())
                if (const Object* o = doc.find(id); o && isFootprint(*o)) feet.push_back(id);
        std::unique_ptr<ON_PolylineCurve> made;
        ObjectId madeFoot = 0;
        if (feet.empty()) {
            double w = R.width.value_or(0), d = R.depth.value_or(0);
            if (const Value* s = args.get("size"); s && s->isArray() && s->items.size() >= 2) {
                w = s->items[0].n, d = s->items[1].n;
                if (s->items.size() >= 3 && s->items[2].n > 0 && !args.get("height")) sizeHeight = s->items[2].n;  // size=[w, d, h]
            }
            if (!(w > 0) || !(d > 0)) {
                std::vector<std::string> cands;
                for (const Object& o : doc.objects())
                    if (isFootprint(o) && !o.hidden && cands.size() < 8) cands.push_back(std::to_string(o.id));
                a.error = "ask: on which footprint? give host= (a closed curve or a closed solid" +
                          (cands.empty() ? std::string(")") : "; in the model: " + join(cands, ", ") + ")") +
                          ", or size=[width, depth] (model units; at=[x, y] its corner), or say the size (\"40 x 25 m\"). Nothing was made.";
                return;
            }
            double x = 0, y = 0;
            if (const Value* p = args.get("at"); p && p->isArray() && p->items.size() >= 2) x = p->items[0].n, y = p->items[1].n;
            ON_Polyline pl;
            for (const ON_3dPoint& q : {ON_3dPoint(x, y, 0), ON_3dPoint(x + w, y, 0), ON_3dPoint(x + w, y + d, 0), ON_3dPoint(x, y + d, 0), ON_3dPoint(x, y, 0)})
                pl.Append(q);
            made = std::make_unique<ON_PolylineCurve>(pl);
            madeFoot = doc.add(*made);
            if (madeFoot) {
                doc.setObjectName(madeFoot, "Mass footprint");
                feet.push_back(madeFoot);
                a.lines.push_back("footprint " + num(w) + " x " + num(d) + " at (" + num(x) + ", " + num(y) + "): id " + std::to_string(madeFoot));
            }
        }
        if (feet.empty()) return void(a.error = "no footprint could be made");
        // Height: height=, the words, storeys x storey height, a tower's 90 m or 30 m.
        // Pixel cells are cubes unless a storey height is given (scoring 59E-2: 9 storeys of 3.3 m in 5 m cells).
        const double sh = args.get("storey_height") ? args.num("storey_height") : R.pixelCell.value_or(0);
        int storeys = args.get("storeys") ? int(std::lround(args.num("storeys"))) : R.storeys.value_or(0);
        double H = args.get("height") ? args.num("height") : sizeHeight > 0 ? sizeHeight : R.height.value_or(0);
        if (!(H > 0) && storeys > 0) H = storeys * (sh > 0 ? sh : 3.5 * M);
        if (storeys > 0 && H > 0) massStoreyH = H / storeys;
        bool heightSaid = H > 0;
        std::vector<ObjectId> pieces;
        std::vector<std::string> notes;
        int faces = 0;
        for (ObjectId id : feet) {
            const Object* o = doc.find(id);
            if (!o) continue;
            ms::Request rq;
            rq.m = M, rq.tol = doc.absoluteTolerance(), rq.storeys = storeys, rq.storeyHeight = sh > 0 ? sh : 3.5 * M, rq.ops = ops, rq.form = form;
            if (!ms::planFromGeometry(*o->geometry, rq.tol, rq, why)) return void(a.error = "footprint " + std::to_string(id) + ": " + why);
            if (heightSaid) rq.height = H;
            else if (!(rq.height > 0)) {
                rq.height = (R.tower ? 90 : 30) * M;
                notes.push_back("no height said: " + num(rq.height) + (R.tower ? " (a tower's 90 m)" : " (30 m)") + "; say height= or \"120 m tall\"");
            }
            const ms::Form F = ms::makeForm(rq);
            if (!F.ok) return void(a.error = "nothing made on footprint " + std::to_string(id) + ": " + F.why + " (nothing is quietly changed: change the ops or the form)");
            for (const auto& p : F.pieces) {
                const ObjectId nid = doc.add(*p.brep);
                if (!nid) continue;
                doc.setObjectName(nid, "Mass / " + p.kind + (p.label.empty() ? std::string() : " " + p.label) + (p.shown ? std::string() : " (rough: build on it)"));
                if (p.colour != ON_Color::UnsetColor) doc.setObjectColor(nid, p.colour);
                if (p.kind == "panel" && !p.label.empty()) doc.setObjectUserStrings(nid, {{"flow.panel", p.label}});  // card 59E-2: check curved counts them
                pieces.push_back(nid);
                a.made.push_back(nid);
                if (p.cut && p.brep->IsSolid()) masses.push_back(nid);
            }
            for (const auto& t : F.notes) notes.push_back(t);
            faces += F.faces;
            std::string line = "mass on footprint " + std::to_string(id) + ": " + std::to_string(F.pieces.size()) + " pieces, " + std::to_string(F.faces) +
                               " faces, " + num(F.height) + " high, " + std::to_string(F.storeys) + " storeys";
            if (F.slope >= 0) line += "; roof slope 1:" + num(std::round(1 / std::max(F.slope, 1e-9) * 10) / 10) + (F.walkable ? " (walkable)" : " (not walkable: steeper than 1:12)");
            a.lines.push_back(line);
        }
        if (madeFoot) doc.remove(madeFoot), a.lines.back() += " (its footprint curve not kept)";
        a.lines.insert(a.lines.begin() + (R.read.empty() ? 0 : 1), "made: MassForm Ops=\"" + opsText + "\"" + (formText.empty() ? std::string() : " Form=\"" + formText + "\""));
        for (const auto& t : notes) a.notes.push_back(t);
        if (pieces.empty()) return void(a.error = "nothing was made");
        massbuilding::tagBlock(doc, masses, form.kind == "none" ? std::string() : form.kind);  // card 59G: a block's cells are built on together
        if (saysOld) tagOld(masses);  // card 74C1
        doc.setSelection(pieces);
    } else {
        // The building on masses already there: host=, the selected, or the only one.
        for (ObjectId id : hosts)
            if (const Object* o = doc.find(id); o && massbuilding::isMass(*o)) masses.push_back(id);
            else return void(a.error = "host " + std::to_string(id) + " is not a mass (a closed polysurface, extrusion, SubD or closed mesh)");
        if (masses.empty())
            for (ObjectId id : doc.selected())
                if (const Object* o = doc.find(id); o && massbuilding::isMass(*o)) masses.push_back(id);
        if (masses.empty()) {
            std::vector<ObjectId> all;
            for (const Object& o : doc.objects())
                if (!o.hidden && massbuilding::isMass(o) && doc.layerShown(o.layer)) all.push_back(o.id);
            if (all.size() == 1) masses = all;
            else {
                std::vector<std::string> c;
                for (ObjectId id : all)
                    if (c.size() < 10) c.push_back(std::to_string(id));
                a.error = all.empty() ? std::string("there is no mass to build on: make one first (say=\"a tower twisted 30 degrees\") or give host=. Nothing was made.")
                                      : "ask: which mass? give host= (one id or a list: a pixel block's cells together), of: " + join(c, ", ") +
                                            (all.size() > c.size() ? " ..." : "") + ". Nothing was made.";
                return;
            }
        }
    }
    if (!building) {
        curvedSummary(doc, masses, a);
        a.notes.push_back("only the mass: building=true (or say \"make it a building\") builds on it (BuildingFromMass); screenshot view=\"Perspective\" from=\"SW\" "
                          "looks at it framed; check checks=[\"curved\"] gives each item in full");
        return;
    }
    if (masses.empty()) return void(a.error = "the form made no closed mass to build on");
    massbuilding::Options o;
    o.style = style;
    if (!function.empty()) o.function = function;
    if (args.get("storeys")) o.storeys = int(std::lround(args.num("storeys")));
    else if (R.storeys) o.storeys = *R.storeys;  // the storeys said are the building's too
    if (args.get("storey_height")) o.storeyHeight = args.num("storey_height");
    else if (massStoreyH > 0) o.storeyHeight = massStoreyH;
    else if (R.pixelCell && makeMass) o.storeyHeight = *R.pixelCell;  // card 59G: a storey a cell (a style's 3.3 m storeys left low bands in 5 m cells)
    o.structure = args.str("structure", "none");
    if (const Value* v = args.get("facade"); v && v->isString()) o.facade = v->s;  // card 59G
    if (const Value* v = args.get("floors"); v && v->isBool()) o.floors = v->b;
    const massbuilding::Result B = massbuilding::make(doc, masses, o);
    if (!B.ok) return void(a.error = "BuildingFromMass: " + B.why);
    for (ObjectId id : B.objects) a.made.push_back(id);
    a.lines.push_back("building (BuildingFromMass " + o.toText() + "): " + B.said);
    if (o.structure == "none") a.notes.push_back("no structure drawn: structure=\"regular\" draws 52C's frame + skin");
    curvedSummary(doc, masses, a);
    a.notes.push_back("look at it: screenshot view=\"Perspective\" from=\"SW\" (framed in one call); check checks=[\"curved\"] gives each item in full (the line above is its "
                      "summary); read_building reads the storeys, areas and facade; change the mass and the building follows a second later");
}

}  // namespace dn::arch::intent

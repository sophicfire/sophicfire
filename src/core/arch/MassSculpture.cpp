// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 5): intent op=mass with a form language: a sculptor's manner
// or a sculpture method made into a mass ("塞拉的板做成一个展亭", "a pavilion of Serra's steel bands", form_style=ID). The
// language runs on a plain box mass of the size said (or the use's: a pavilion 14 x 9 m and 4.2 m high, an entrance
// sculpture 4.5 m tall), as FormStyle would, and the result is one object (in the call's one undo step). A reading left
// open is asked back with candidates; nothing is guessed. Lengths in the model's units. Our own code.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>

#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/FormStylePhrase.h"
#include "core/StyleFit.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/MassPhrase.h"

namespace dn::arch::intent {

namespace {

using json::Value;
namespace sy = dn::form::say;
using Json = dn::json::Value;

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

}  // namespace

bool sculptureMass(Document& doc, const Value& args, const dn::arch::mass::say::Reading& R, Answer& a)
{
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const std::string said = args.str("say");
    const sy::Reading F = said.empty() ? sy::Reading{} : sy::read(said);
    std::string token;
    if (const Value* v = args.get("form_style"); v && v->isString() && !v->s.empty()) token = v->s;
    if (token.empty()) {
        // Words batch 59 reads itself (Gehry's crumple, Hadid's flow) stay batch 59's.
        std::string low = said;
        for (char& c : low)
            if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
        const bool fiftyNine = low.find("gehry") != std::string::npos || low.find("hadid") != std::string::npos || low.find("zaha") != std::string::npos ||
                               said.find("盖里") != std::string::npos || said.find("哈迪德") != std::string::npos || said.find("扎哈") != std::string::npos;
        if (fiftyNine) return false;
        const bool sculptural = F.family == "sculpture" || F.pavilion || F.use == "entrance sculpture" || F.use == "public sculpture";
        bool named = false;
        for (const auto& p : F.parts) named = named || p.how == "person" || p.how == "name";
        std::string lead;
        if (!F.parts.empty()) {
            Json s;
            std::string w;
            if (dn::style::forms().resolve(F.parts.front().id, s, w)) lead = dn::style::text(s, "about", "family");
        }
        if (!F.ask.empty() && sculptural && R.ops.empty() && R.form.empty()) {
            a.error = "ask: " + F.ask + "\n  candidates (call again with one of them, beside the rest):";
            for (const auto& c : F.candidates) a.error += "\n  - form_style=\"" + c + "\"";
            a.error += "\n(Nothing was made: find_styles kind=form lists the languages.)";
            return true;
        }
        if (F.parts.empty() && !F.unknown.empty() && sculptural && R.ops.empty() && R.form.empty()) {
            a.error = "ask: \"" + F.unknown.front() + "\" is not a form language in the library: write one (describe_style kind=form name=schema; write_style "
                      "kind=form style={...} keeps it in the document), then call again with form_style=<its id>; or name a near one (find_styles kind=form). "
                      "Nothing was made.";
            return true;
        }
        const bool wants = !F.parts.empty() && named && (lead == "sculpture" || sculptural);
        if (!wants) return false;
        if (!R.ops.empty()) {
            a.error = "ask: the words say both a curved-mass operation (" + join(R.read, "; ") + ") and a form language (" + F.parts.front().id +
                      "): which one makes the mass?\n  candidates (call again with one of them, beside the rest):\n  - form_style=\"" + F.parts.front().id +
                      "\" (the language on a plain mass)\n  - ops=\"" + join(R.ops, "; ") + "\"" + (R.form.empty() ? std::string() : " form=\"" + R.form + "\"") +
                      " (the curved mass, no language)\n(Nothing was made.)";
            return true;
        }
        token = F.parts.front().id;
        for (size_t i = 1; i < F.parts.size(); ++i) token += "+" + F.parts[i].id + ":" + num(std::round(F.parts[i].weight * 100) / 100);
        if (!R.form.empty()) a.notes.push_back("the words also read as a curved-mass form (" + R.form + "): the form language named was taken; give form= for that one");
    }
    Json style;
    std::string why;
    {
        std::vector<std::string> parts;
        std::string cur;
        for (char c : token) {
            if (c == '+') parts.push_back(cur), cur.clear();
            else cur += c;
        }
        parts.push_back(cur);
        if (!dn::style::forms().resolve(parts.front(), style, why)) return a.error = "form_style \"" + token + "\": " + why + " (find_styles kind=form lists them)", true;
        if (parts.size() > 1) {
            std::string rest;
            for (size_t i = 1; i < parts.size(); ++i) rest += (i > 1 ? "," : "") + parts[i];
            dn::style::Mix m;
            Json mixed;
            if (!dn::style::forms().readMix(rest, m, why) || !dn::style::forms().mix(style, m, mixed, why)) return a.error = "form_style \"" + token + "\": " + why, true;
            style = mixed;
        }
    }
    // The size: size=, the words', else the use's, in metres.
    double w = R.width.value_or(0), d = R.depth.value_or(0), h = R.height.value_or(0);
    if (const Value* s = args.get("size"); s && s->isArray() && s->items.size() >= 2) {
        w = s->items[0].n, d = s->items[1].n;
        if (s->items.size() >= 3) h = s->items[2].n;
    }
    if (const Value* v = args.get("height"); v && v->isNumber()) h = v->n;
    const bool upright = F.use == "entrance sculpture";
    const double* sm = F.sizeMetres;
    const bool useSize = sm[0] > 0;
    if (!(w > 0)) w = (useSize ? (upright ? sm[1] : sm[0]) : 14) * M;
    if (!(d > 0)) d = (useSize ? (upright ? sm[2] : sm[1]) : 9) * M;
    if (!(h > 0)) h = (useSize ? (upright ? sm[0] : sm[2]) : 4.2) * M;
    double x = 0, y = 0;
    if (const Value* p = args.get("at"); p && p->isArray() && p->items.size() >= 2) x = p->items[0].n, y = p->items[1].n;
    const ON_3dPoint c[8] = {ON_3dPoint(x, y, 0), ON_3dPoint(x + w, y, 0), ON_3dPoint(x + w, y + d, 0), ON_3dPoint(x, y + d, 0),
                             ON_3dPoint(x, y, h), ON_3dPoint(x + w, y, h), ON_3dPoint(x + w, y + d, h), ON_3dPoint(x, y + d, h)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    if (!box) return a.error = "the mass could not be made", true;
    Json ops;
    if (!dn::form::opsOf(style, Json::object(), ops, why)) return a.error = "form_style: " + why, true;
    dn::form::RunOptions o;
    o.tol = doc.absoluteTolerance();
    o.units = doc.units();
    const dn::form::MovesRun run = dn::form::runMoves(*box, ops, style, o);
    if (!run.error.empty() || !run.result) return a.error = "form_style " + style.str("id") + ": " + (run.error.empty() ? std::string("nothing made") : run.error), true;
    const ObjectId id = doc.add(*run.result);
    if (!id) return a.error = "the result could not be added", true;
    const std::string nm = dn::style::text(style, "about", "name", style.str("id"));
    doc.setObjectName(id, std::string(F.pavilion ? "Pavilion / " : !F.use.empty() ? "Sculpture / " : "Mass / ") + nm);
    if (const std::string col = dn::style::text(style, "surface", "colour"); dn::style::isColour(col))
        doc.setObjectColor(id, ON_Color(std::stoi(col.substr(1, 2), nullptr, 16), std::stoi(col.substr(3, 2), nullptr, 16), std::stoi(col.substr(5, 2), nullptr, 16)));
    doc.setObjectUserStrings(id, {{"dn.form_language", style.str("id")}});
    a.made.push_back(id);
    std::string r = "read: form language " + style.str("id") + " (" + nm + ")";
    if (!F.use.empty()) r += "; for " + F.use;
    if (!R.read.empty()) r += "; also " + join(R.read, "; ");
    a.lines.push_back(r);
    a.lines.push_back("mass " + num(w) + " x " + num(d) + " x " + num(h) + " at (" + num(x) + ", " + num(y) + ") made in the form language: " +
                      std::to_string(run.done()) + " of " + std::to_string(run.steps.size()) + " operations done; object " + std::to_string(id));
    for (const auto& st : run.steps)
        if (st.status != "done") a.notes.push_back("step " + std::to_string(st.index) + " " + st.op + ": " + st.status + (st.why.empty() ? "" : " - " + st.why));
    std::string fit = dn::form::styleFit(*run.result, style, doc.absoluteTolerance()).text();
    while (!fit.empty() && fit.back() == '\n') fit.pop_back();
    a.lines.push_back(fit);
    for (const auto& n : F.notes) a.notes.push_back(n);
    bool building = R.building;
    if (const Value* v = args.get("building"); v && v->isBool()) building = v->b;
    if (building) {
        const ON_Brep* b = ON_Brep::Cast(run.result.get());
        if (!b || !b->IsSolid() || dn::form::pieceCount(*b) != 1) {
            a.notes.push_back("no storeys built: the language's result is not one closed mass (bands, plates or several pieces): the pavilion is the form itself");
        } else {
            massbuilding::Options bo;
            bo.structure = args.str("structure", "none");
            const massbuilding::Result B = massbuilding::make(doc, {id}, bo);
            if (!B.ok) a.notes.push_back("BuildingFromMass: " + B.why);
            else {
                for (ObjectId bid : B.objects) a.made.push_back(bid);
                a.lines.push_back("building (BuildingFromMass): " + B.said);
            }
        }
    }
    doc.setSelection({id});
    a.notes.push_back("look at it: screenshot view=\"Perspective\" from=\"SW\"; another language: form_style=<id> (find_styles kind=form); compare several: "
                      "compare_styles kind=form ids=[" + std::to_string(id) + "] styles=[...]");
    return true;
}

}  // namespace dn::arch::intent

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39L (docs/commands/batch39_plan.md): parts and relations kept with the model, and their check.
#include "core/PartStructure.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>

#include "core/Document.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string num(double d)
{
    if (std::fabs(d) < 5e-7) return "0";
    std::ostringstream s;
    s.precision(4);
    s << d;
    return s.str();
}

std::string quoted(const std::string& s) { return "'" + s + "'"; }

std::string idsText(const std::vector<long long>& ids)
{
    std::string s;
    for (long long id : ids) s += (s.empty() ? "#" : " #") + std::to_string(id);
    return s;
}

// The keys each relation takes beside type and note; the first part key is its subject.
struct RelationForm {
    const char* type;
    std::vector<const char*> partKeys;  // keys naming parts ("parts" a list, the others one part)
    std::vector<const char*> other;
    const char* example;
};

const std::vector<RelationForm>& forms()
{
    static const std::vector<RelationForm> f = {
        {"symmetric", {"parts", "part", "about"}, {"plane", "at"},
         "{\"type\": \"symmetric\", \"parts\": [\"leg\"], \"plane\": \"x\"} (plane x: mirrored across x, the YZ plane; at= its x, "
         "or about= a part whose middle it goes through; left out: the middle of all the structure's objects)"},
        {"array", {"part"}, {"count", "along", "spacing"},
         "{\"type\": \"array\", \"part\": \"slat\", \"count\": 5, \"along\": \"x\", \"spacing\": 40}"},
        {"on", {"part", "on"}, {}, "{\"type\": \"on\", \"part\": \"top\", \"on\": \"leg\"} (the part rests on the other: its bottom on the other's top)"},
        {"attached", {"part", "to"}, {"face"},
         "{\"type\": \"attached\", \"part\": \"handle\", \"to\": \"body\", \"face\": \"right\"} (face: top, bottom, left, right, front, back of the other; "
         "left out: any side)"},
        {"inside", {"part", "in"}, {}, "{\"type\": \"inside\", \"part\": \"drawer\", \"in\": \"carcass\"}"},
        {"aligned", {"parts", "part"}, {"by"},
         "{\"type\": \"aligned\", \"parts\": [\"leg\", \"rail\"], \"by\": \"bottom\"} (by: top, bottom, left, right, front, back, center_x, center_y, "
         "center_z, axis_x, axis_y, axis_z)"},
        {"same_size", {"parts", "part"}, {}, "{\"type\": \"same_size\", \"parts\": [\"leg\"]} (every object of the parts the same box size)"},
    };
    return f;
}

const RelationForm* formOf(const std::string& type)
{
    for (const RelationForm& f : forms())
        if (type == f.type) return &f;
    return nullptr;
}

int axisOf(const std::string& s)
{
    const std::string l = lower(trim(s));
    if (l == "x" || l == "yz" || l == "center_x" || l == "axis_x") return 0;
    if (l == "y" || l == "xz" || l == "zx" || l == "center_y" || l == "axis_y") return 1;
    if (l == "z" || l == "xy" || l == "center_z" || l == "axis_z") return 2;
    return -1;
}

// A side by name: axis and sign (+1 the max side).
bool sideOf(const std::string& s, int& axis, int& sign)
{
    static const std::map<std::string, std::pair<int, int>> sides = {
        {"top", {2, 1}},   {"bottom", {2, -1}}, {"right", {0, 1}}, {"left", {0, -1}}, {"back", {1, 1}}, {"front", {1, -1}},
        {"+x", {0, 1}},    {"-x", {0, -1}},     {"+y", {1, 1}},    {"-y", {1, -1}},   {"+z", {2, 1}},  {"-z", {2, -1}},
        {"max_x", {0, 1}}, {"min_x", {0, -1}},  {"max_y", {1, 1}}, {"min_y", {1, -1}}, {"max_z", {2, 1}}, {"min_z", {2, -1}}};
    const auto it = sides.find(lower(trim(s)));
    if (it == sides.end()) return false;
    axis = it->second.first, sign = it->second.second;
    return true;
}

double centre(const PartBox& b, int k) { return 0.5 * (b.min[k] + b.max[k]); }
double size(const PartBox& b, int k) { return b.max[k] - b.min[k]; }

PartBox unionOf(const std::vector<PartBox>& boxes)
{
    PartBox u;
    for (int k = 0; k < 3; ++k) u.min[k] = 1e300, u.max[k] = -1e300;
    for (const PartBox& b : boxes)
        for (int k = 0; k < 3; ++k) u.min[k] = std::min(u.min[k], b.min[k]), u.max[k] = std::max(u.max[k], b.max[k]);
    return u;
}

// The gap between two boxes (0 when they touch or overlap).
double boxGap(const PartBox& a, const PartBox& b)
{
    double s = 0;
    for (int k = 0; k < 3; ++k) {
        const double g = std::max({a.min[k] - b.max[k], b.min[k] - a.max[k], 0.0});
        s += g * g;
    }
    return std::sqrt(s);
}

bool overlapsXY(const PartBox& a, const PartBox& b, double tol)
{
    for (int k = 0; k < 2; ++k)
        if (a.min[k] > b.max[k] + tol || b.min[k] > a.max[k] + tol) return false;
    return true;
}

}  // namespace

const std::vector<std::string>& relationTypes()
{
    static const std::vector<std::string> t = [] {
        std::vector<std::string> v;
        for (const RelationForm& f : forms()) v.push_back(f.type);
        return v;
    }();
    return t;
}

const StructPart* PartStructure::part(const std::string& name) const
{
    const std::string l = lower(trim(name));
    for (const StructPart& p : parts)
        if (lower(p.name) == l) return &p;
    return nullptr;
}

std::optional<PartStructure> readPartStructure(const json::Value& v, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<PartStructure> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (!v.isObject()) return fail("the structure is {\"level\": \"structure\", \"what\": ..., \"parts\": [...], \"relations\": [...]}");
    PartStructure s;
    for (const auto& [k, val] : v.fields) {
        if (k == "level" || k == "name" || k == "what" || k == "parts" || k == "relations" || k == "why" || k == "calls" || k == "kind" ||
            k == "symmetry" || k == "strategy")
            continue;
        return fail("the structure has '" + k + "': it takes kind, symmetry, strategy, what, parts and relations");
    }
    // Card 39X: how the whole is formed.
    if (const json::Value* st = v.get("strategy")) {
        const std::string example =
            "\"strategy\": {\"approach\": \"SubD box modeling\", \"why\": \"one-piece cast form: the limbs grow out of the seat\", \"steps\": "
            "[\"a flat SubD grid for the seat\", \"extrude the four legs from its corner faces\", \"extrude the two arms from its side faces and "
            "merge them at the back\"]} (source \"user\" when the user gave it)";
        if (!st->isObject()) return fail("strategy is an object: " + example);
        for (const auto& [k, val] : st->fields)
            if (k != "approach" && k != "why" && k != "steps" && k != "source") return fail("strategy has '" + k + "': it takes approach, why, steps, source: " + example);
        StructStrategy& g = s.strategy;
        g.approach = trim(st->str("approach"));
        if (g.approach.empty())
            return fail("strategy needs its approach, the forming method for the whole (SubD box modeling, NURBS parts joined, pipes along a "
                        "skeleton, solid cutting, revolve / extrude profiles, or a mix): " + example);
        if (const json::Value* src = st->get("source")) {
            g.source = lower(trim(src->isString() ? src->s : std::string()));
            if (g.source != "ai" && g.source != "user") return fail("strategy's source is \"user\" (the user gave it) or \"ai\" (yours, the default)");
        }
        g.why = trim(st->str("why"));
        if (g.why.empty() && g.source != "user") return fail("strategy needs its why: what makes this approach fit this object: " + example);
        const json::Value* steps = st->get("steps");
        if (!steps || !steps->isArray()) return fail("strategy needs its steps, 3 to 6 big steps in order: " + example);
        for (const json::Value& e : steps->items) {
            if (!e.isString() || trim(e.s).empty()) return fail("strategy's steps are text, one big step each: " + example);
            g.steps.push_back(trim(e.s));
        }
        if (g.steps.size() < 3 || g.steps.size() > 6)
            return fail("strategy has " + std::to_string(g.steps.size()) + " steps: give 3 to 6 big steps (the whole object's forming order, not "
                        "each command): " + example);
        g.given = true;
    }
    // Card 39X: what kind of thing it is, and its default mirror plane.
    if (const json::Value* kd = v.get("kind")) {
        if (!kd->isString() || trim(kd->s).empty())
            return fail("kind is text: what kind of thing it is, as you would name it (\"armchair\", \"desk lamp\", \"a bench with a planter\")");
        s.kind = trim(kd->s);
    }
    if (const json::Value* sy = v.get("symmetry")) {
        const std::string example =
            "\"symmetry\": \"x\" (mirrored across the YZ plane through the middle; \"x=0\" places it), or {\"plane\": \"none\", \"basis\": \"the evidence "
            "in the image\"}";
        std::string plane;
        const json::Value* at = nullptr;
        if (sy->isString()) {
            plane = sy->s;
        } else if (sy->isObject()) {
            for (const auto& [k, val] : sy->fields)
                if (k != "plane" && k != "at" && k != "basis") return fail("symmetry has '" + k + "': it takes plane, at, basis: " + example);
            plane = sy->str("plane");
            at = sy->get("at");
            if (const json::Value* b = sy->get("basis")) {
                if (!b->isString()) return fail("symmetry's basis is text: " + example);
                s.symmetry.basis = trim(b->s);
            }
        } else {
            return fail("symmetry is " + example);
        }
        plane = lower(trim(plane));
        if (const size_t eq = plane.find('='); eq != std::string::npos) {  // "x=0"
            const std::string n = trim(plane.substr(eq + 1));
            char* end = nullptr;
            const double d = n.empty() ? 0 : std::strtod(n.c_str(), &end);
            if (n.empty() || !end || *end) return fail("symmetry '" + plane + "': after '=' comes the plane's place, a number: " + example);
            s.symmetry.hasAt = true, s.symmetry.at = d;
            plane = trim(plane.substr(0, eq));
        }
        if (at) {
            if (!at->isNumber()) return fail("symmetry's at is a number (the plane's place on its axis): " + example);
            s.symmetry.hasAt = true, s.symmetry.at = at->n;
        }
        s.symmetry.given = true;
        if (plane == "none" || plane == "no" || plane == "asymmetric") {
            s.symmetry.axis = -1;
            if (s.symmetry.basis.empty())
                return fail("symmetry none needs its basis: the kind's generic structure is taken as symmetric unless the image clearly shows "
                            "otherwise; write that evidence ({\"plane\": \"none\", \"basis\": \"both arms are seen and the left one is lower\"}). "
                            "A part only hidden from the camera is not evidence: it follows the generic structure");
        } else {
            s.symmetry.axis = plane.size() <= 2 ? axisOf(plane) : -1;
            if (s.symmetry.axis < 0) return fail("symmetry '" + plane + "' is not a plane: " + example);
        }
    }
    if (const json::Value* c = v.get("calls"); c && !(c->isArray() && c->items.empty()))
        return fail("the structure step has calls: it only says what the parts are; put the calls in the steps after it");
    if (const json::Value* w = v.get("what")) {
        if (!w->isString()) return fail("what is text: what the thing is, or how a few things go together");
        s.what = trim(w->s);
    }
    const json::Value* parts = v.get("parts");
    if (!parts || !parts->isArray() || parts->items.empty())
        return fail("the structure needs parts: [{\"name\": \"leg\", \"role\": \"holds the top up\", \"count\": 4, \"seen\": true}, ...]");
    std::set<std::string> names;
    int i = 0;
    for (const json::Value& p : parts->items) {
        ++i;
        if (!p.isObject()) return fail("part " + std::to_string(i) + " is not an object {name, role, count, seen | inferred, basis}");
        StructPart sp;
        for (const auto& [k, val] : p.fields)
            if (k != "name" && k != "role" && k != "count" && k != "seen" && k != "inferred" && k != "basis" && k != "ask" && k != "objects")
                return fail("part " + std::to_string(i) + " has '" + k + "': a part takes name, role, count, seen or inferred, basis, ask, objects");
        sp.name = trim(p.str("name"));
        if (sp.name.empty()) return fail("part " + std::to_string(i) + " has no name");
        if (!names.insert(lower(sp.name)).second) return fail("two parts are named '" + sp.name + "': give each part once (count says how many)");
        sp.role = trim(p.str("role"));
        if (const json::Value* c = p.get("count")) {
            if (!c->isNumber() || c->n < 1 || std::fabs(c->n - std::round(c->n)) > 1e-9)
                return fail("part '" + sp.name + "': count is a whole number, 1 or more");
            sp.count = int(std::lround(c->n));
        }
        const json::Value* inf = p.get("inferred");
        const json::Value* seen = p.get("seen");
        if (inf && inf->isString()) {
            sp.inferred = true, sp.basis = trim(inf->s);
        } else if (inf && inf->isBool()) {
            sp.inferred = inf->b;
        } else if (inf && !inf->isNull()) {
            return fail("part '" + sp.name + "': inferred is true (with basis) or the basis itself as text");
        }
        if (seen && !seen->isBool()) return fail("part '" + sp.name + "': seen is true or false");
        if (seen && inf && seen->b == sp.inferred) return fail("part '" + sp.name + "': seen and inferred say different things: give one");
        if (seen && !seen->b && !inf) sp.inferred = true;
        if (const json::Value* b = p.get("basis")) {
            if (!b->isString()) return fail("part '" + sp.name + "': basis is text");
            if (sp.basis.empty()) sp.basis = trim(b->s);
        }
        if (sp.inferred && sp.basis.empty())
            return fail("part '" + sp.name + "' is inferred without a basis: say why (\"basis\": \"the back legs are hidden; taken as the front ones\")");
        if (const json::Value* a = p.get("ask")) {
            if (!a->isBool()) return fail("part '" + sp.name + "': ask is true or false");
            sp.ask = a->b;
        }
        if (const json::Value* o = p.get("objects")) {
            if (!o->isArray()) return fail("part '" + sp.name + "': objects is a list of ids or \"$name\"");
            sp.objects = *o;
        }
        s.parts.push_back(std::move(sp));
    }
    i = 0;
    if (const json::Value* rels = v.get("relations")) {
        if (!rels->isArray()) return fail("relations is a list, e.g. [{\"type\": \"symmetric\", \"parts\": [\"leg\"], \"plane\": \"x\"}]");
        for (const json::Value& r : rels->items) {
            ++i;
            const std::string at = "relation " + std::to_string(i);
            if (!r.isObject()) return fail(at + " is not an object {type, ...}");
            const std::string type = lower(trim(r.str("type")));
            const RelationForm* f = formOf(type);
            if (!f) {
                std::string all;
                for (const std::string& t : relationTypes()) all += (all.empty() ? "" : ", ") + t;
                return fail(at + ": type is one of " + all + (type.empty() ? std::string(" (none given)") : " ('" + type + "' is not)"));
            }
            StructRelation sr;
            sr.type = type;
            sr.spec = r;
            for (const auto& [k, val] : r.fields) {
                if (k == "type" || k == "note") continue;
                const bool partKey = std::any_of(f->partKeys.begin(), f->partKeys.end(), [&](const char* p) { return k == p; });
                const bool other = std::any_of(f->other.begin(), f->other.end(), [&](const char* p) { return k == p; });
                if (!partKey && !other) return fail(at + " (" + type + ") has '" + k + "': write it as " + f->example);
            }
            for (const char* key : f->partKeys) {
                const json::Value* pv = r.get(key);
                if (!pv) continue;
                std::vector<std::string> named;
                if (pv->isString()) named.push_back(pv->s);
                else if (pv->isArray())
                    for (const json::Value& e : pv->items) named.push_back(e.isString() ? e.s : std::string());
                else
                    return fail(at + " (" + type + "): " + key + " is a part's name" + (std::string(key) == "parts" ? " list" : ""));
                for (const std::string& n : named) {
                    const StructPart* p = s.part(n);
                    if (!p) return fail(at + " (" + type + ") names part '" + n + "', which is not among the parts");
                    if (std::string(key) == "about") continue;  // a reference, not a subject
                    sr.parts.push_back(p->name);
                }
            }
            const std::string subjectKey = f->partKeys.front();
            const bool needsTwo = type == "on" || type == "attached" || type == "inside";
            if (sr.parts.empty()) return fail(at + " (" + type + ") names no part: " + f->example);
            if (needsTwo && (sr.parts.size() != 2 || !r.get("part")))
                return fail(at + " (" + type + ") is between two parts: " + f->example);
            if (type == "symmetric") {
                const json::Value* pl = r.get("plane");
                if (!pl || !pl->isString() || axisOf(pl->s) < 0 || pl->s.size() > 2)
                    return fail(at + " (symmetric): plane is x, y or z (mirrored across that axis) or yz, xz, xy: " + f->example);
                if (const json::Value* a = r.get("at"); a && !a->isNumber()) return fail(at + " (symmetric): at is a number (the plane's place on its axis)");
            }
            if (type == "array") {
                if (const json::Value* c = r.get("count"); c && (!c->isNumber() || c->n < 2)) return fail(at + " (array): count is 2 or more");
                const json::Value* al = r.get("along");
                if (al && !((al->isString() && axisOf(al->s) >= 0 && al->s.size() == 1) || (al->isArray() && al->items.size() == 3)))
                    return fail(at + " (array): along is x, y, z or a direction [x, y, z]");
                if (const json::Value* sp = r.get("spacing"); sp && (!sp->isNumber() || sp->n <= 0)) return fail(at + " (array): spacing is a length above 0");
            }
            if (type == "attached")
                if (const json::Value* fc = r.get("face")) {
                    int ax = 0, sg = 0;
                    if (!fc->isString() || !sideOf(fc->s, ax, sg)) return fail(at + " (attached): face is top, bottom, left, right, front or back");
                }
            if (type == "aligned") {
                const json::Value* by = r.get("by");
                int ax = 0, sg = 0;
                if (!by || !by->isString() || !(sideOf(by->s, ax, sg) || (lower(by->s).rfind("center_", 0) == 0 && axisOf(by->s) >= 0) ||
                                                (lower(by->s).rfind("axis_", 0) == 0 && axisOf(by->s) >= 0)))
                    return fail(at + " (aligned): " + f->example);
            }
            (void)subjectKey;
            s.relations.push_back(std::move(sr));
        }
    }
    return s;
}

std::string partStructureLacks(const PartStructure& s)
{
    std::vector<std::string> miss;
    if (s.kind.empty()) miss.push_back("kind (what kind of thing it is)");
    if (!s.symmetry.given) miss.push_back("symmetry (its default mirror plane, or none with the evidence)");
    if (!s.strategy.given) miss.push_back("strategy (how the whole is formed: an approach, why, 3 to 6 big steps)");
    if (miss.empty()) return {};
    std::string t = "the structure level needs ";
    for (size_t i = 0; i < miss.size(); ++i) t += (i ? (i + 1 == miss.size() ? " and " : ", ") : "") + miss[i];
    return t + ". Name the kind first, then take its generic parts, joints, symmetry and usual sizes; the image adjusts proportions and shape, "
               "and overrides the generic structure only with clear evidence written as a basis. Then choose how to form the whole (a user's "
               "strategy is taken as given, source \"user\"). Shortest form: {\"level\": \"structure\", \"kind\": \"armchair\", \"symmetry\": \"x\", "
               "\"strategy\": {\"approach\": \"SubD box modeling\", \"why\": \"one-piece cast form\", \"steps\": [\"a flat SubD grid for the seat\", "
               "\"extrude the legs from its corner faces\", \"extrude the arms and merge them at the back\"]}, \"parts\": [{\"name\": \"leg\", "
               "\"count\": 4, \"seen\": true}, {\"name\": \"arm\", \"count\": 2, \"inferred\": \"the far arm is hidden; armchairs have two\"}], "
               "\"relations\": [{\"type\": \"symmetric\", \"parts\": [\"arm\"], \"plane\": \"x\"}]}";
}

// Card BASE-D (docs/commands/base_surface.md): a curved, organic, product or vehicle form (by its kind) whose strategy
// does not start from a clean base surface gets one line pointing at it; empty otherwise. Card CAGE: for a vehicle,
// product or organic body the line points at the section table (SectionCage).
std::string baseSurfaceHint(const PartStructure& s)
{
    auto low = [](std::string t) {
        for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
        return t;
    };
    const std::string kind = low(s.kind), approach = low(s.strategy.approach);
    if (kind.empty()) return {};
    auto any = [&](std::initializer_list<const char*> words) {
        for (const char* w : words)
            if (kind.find(w) != std::string::npos) return true;
        return false;
    };
    const bool curved = any({"building", "tower", "pavilion", "canopy", "shell roof", "stadium", "museum", "office", "建筑", "楼", "馆", "塔"});
    const bool body = any({"car", "vehicle", "van", "truck", "bus", "boat", "hull", "yacht", "scooter", "motorcycle", "aircraft", "fuselage",
                           "product", "appliance", "handset", "helmet", "mouse", "kettle", "bottle", "organic", "creature", "body",
                           "汽车", "车", "船", "产品", "有机"});
    if (!curved && !body) return {};
    const bool based = approach.find("base surface") != std::string::npos || approach.find("base mesh") != std::string::npos ||
                       approach.find("基面") != std::string::npos;
    if (curved && !body) {
        if (based) return {};
        return "hint: a curved " + s.kind + " is best formed as \"base surface + detail layer\": one lean continuous SubD base (the big form, "
               "proportions and a few through-running feature loops, checked with check base_surface), then the details in their own "
               "layer put on it with ConformTo (get_guide topic=base_surface); after each stage compare it with the subject, biggest "
               "difference first (check likeness: get_guide topic=likeness).";
    }
    const bool cage = approach.find("section") != std::string::npos || approach.find("cage") != std::string::npos ||
                      approach.find("截面") != std::string::npos;
    for (const std::string& st : s.strategy.steps)
        if (low(st).find("sectioncage") != std::string::npos) return {};
    if (based && cage) return {};
    return "hint: a " + s.kind + " is best formed as \"base surface + detail layer\" with its base mesh planned as a section table: stations "
           "along it, the same number of points each, a half mirrored; made in one go with SectionCage (named creases, recesses for the "
           "wheel wells), then FitBase KeepCreases=Yes and FormHandle, checked with check base_surface; details later with ConformTo "
           "(get_guide topic=base_surface); after each stage (proportions, turns, outline per view, main lines) check likeness and fix the "
           "biggest difference first (get_guide topic=likeness).";
}

std::vector<std::string> strategyLines(const StructStrategy& g)
{
    std::vector<std::string> out;
    if (!g.given) return out;
    out.push_back(std::string("strategy (") + (g.source == "user" ? "given by the user" : "chosen by the AI") + "): " + g.approach +
                  (g.why.empty() ? "" : ": " + g.why));
    for (size_t i = 0; i < g.steps.size(); ++i) out.push_back("  " + std::to_string(i + 1) + ". " + g.steps[i]);
    return out;
}

namespace {

std::string symmetryWords(const StructSymmetry& y)
{
    if (!y.given) return {};
    if (y.axis < 0) return "none (" + y.basis + ")";
    return std::string("mirrored across ") + (y.axis == 0 ? "x" : y.axis == 1 ? "y" : "z") + (y.hasAt ? " = " + num(y.at) : std::string(" (the middle)")) +
           (y.basis.empty() ? "" : " (" + y.basis + ")");
}

}  // namespace

json::Value partStructureJson(const PartStructure& s)
{
    json::Value v = json::Value::object();
    if (!s.kind.empty()) v.set("kind", json::Value::string(s.kind));
    if (s.symmetry.given) {
        json::Value y = json::Value::object();
        y.set("plane", json::Value::string(s.symmetry.axis < 0 ? "none" : s.symmetry.axis == 0 ? "x" : s.symmetry.axis == 1 ? "y" : "z"));
        if (s.symmetry.hasAt) y.set("at", json::Value::number(s.symmetry.at));
        if (!s.symmetry.basis.empty()) y.set("basis", json::Value::string(s.symmetry.basis));
        v.set("symmetry", y);
    }
    if (s.strategy.given) {
        json::Value g = json::Value::object();
        g.set("approach", json::Value::string(s.strategy.approach));
        if (!s.strategy.why.empty()) g.set("why", json::Value::string(s.strategy.why));
        json::Value steps = json::Value::array();
        for (const std::string& st : s.strategy.steps) steps.push(json::Value::string(st));
        g.set("steps", steps);
        g.set("source", json::Value::string(s.strategy.source));
        v.set("strategy", g);
    }
    if (!s.what.empty()) v.set("what", json::Value::string(s.what));
    json::Value parts = json::Value::array();
    for (const StructPart& p : s.parts) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(p.name));
        if (!p.role.empty()) o.set("role", json::Value::string(p.role));
        o.set("count", json::Value::number(p.count));
        if (p.inferred) {
            o.set("inferred", json::Value::boolean(true));
            o.set("basis", json::Value::string(p.basis));
        } else {
            o.set("seen", json::Value::boolean(true));
        }
        if (p.ask) o.set("ask", json::Value::boolean(true));
        parts.push(o);
    }
    v.set("parts", parts);
    json::Value rels = json::Value::array();
    for (const StructRelation& r : s.relations) rels.push(r.spec);
    v.set("relations", rels);
    return v;
}

std::string relationWords(const StructRelation& r)
{
    const json::Value& s = r.spec;
    auto list = [&](size_t from) {
        std::string t;
        for (size_t i = from; i < r.parts.size(); ++i) t += (t.empty() ? "" : ", ") + quoted(r.parts[i]);
        return t;
    };
    if (r.type == "symmetric") {
        std::string t = "symmetric " + list(0) + " across " + lower(s.str("plane"));
        if (const json::Value* a = s.get("at")) t += " at " + num(a->n);
        if (const json::Value* a = s.get("about")) t += " about " + quoted(a->s);
        return t;
    }
    if (r.type == "array") {
        std::string t = "array of " + list(0);
        if (const json::Value* c = s.get("count")) t += ", " + num(c->n);
        if (const json::Value* a = s.get("along")) t += " along " + (a->isString() ? a->s : std::string("[" + num(a->items[0].n) + ", " + num(a->items[1].n) + ", " + num(a->items[2].n) + "]"));
        if (const json::Value* sp = s.get("spacing")) t += " every " + num(sp->n);
        return t;
    }
    if (r.type == "on") return quoted(r.parts[0]) + " on " + quoted(r.parts[1]);
    if (r.type == "attached") return quoted(r.parts[0]) + " attached to " + quoted(r.parts[1]) + (s.get("face") ? " (" + s.str("face") + ")" : "");
    if (r.type == "inside") return quoted(r.parts[0]) + " inside " + quoted(r.parts[1]);
    if (r.type == "aligned") return "aligned " + list(0) + " by " + s.str("by");
    return "same size " + list(0);
}

std::vector<std::string> partStructureLines(const PartStructure& s)
{
    std::vector<std::string> out;
    if (!s.kind.empty()) out.push_back("kind: " + s.kind);
    if (s.symmetry.given) out.push_back("symmetry: " + symmetryWords(s.symmetry));
    for (const std::string& l : strategyLines(s.strategy)) out.push_back(l);
    if (const std::string h = baseSurfaceHint(s); !h.empty()) out.push_back(h);  // card BASE-D
    if (!s.what.empty()) out.push_back("what: " + s.what);
    for (const StructPart& p : s.parts)
        out.push_back("part " + quoted(p.name) + (p.count != 1 ? " x" + std::to_string(p.count) : std::string()) + (p.role.empty() ? "" : ": " + p.role) +
                      (p.inferred ? " (inferred: " + p.basis + ")" : " (seen)") + (p.ask ? " [ask]" : ""));
    for (const StructRelation& r : s.relations) out.push_back("relation: " + relationWords(r));
    return out;
}

std::vector<std::string> partStructureChanges(const PartStructure& before, const PartStructure& after)
{
    std::vector<std::string> out;
    if (before.kind != after.kind && !after.kind.empty()) out.push_back("kind: " + (before.kind.empty() ? std::string("(none)") : before.kind) + " -> " + after.kind);
    if (after.symmetry.given && symmetryWords(before.symmetry) != symmetryWords(after.symmetry))
        out.push_back("symmetry: " + (before.symmetry.given ? symmetryWords(before.symmetry) : std::string("(none said)")) + " -> " + symmetryWords(after.symmetry));
    if (after.strategy.given && (before.strategy.approach != after.strategy.approach || before.strategy.steps != after.strategy.steps ||
                                 before.strategy.source != after.strategy.source))
        out.push_back("strategy: " + (before.strategy.given ? before.strategy.approach : std::string("(none)")) + " -> " + after.strategy.approach +
                      (after.strategy.source == "user" ? " (given by the user)" : ""));
    if (before.what != after.what && !after.what.empty()) out.push_back("what: " + (before.what.empty() ? std::string("(none)") : before.what) + " -> " + after.what);
    for (const StructPart& p : after.parts) {
        const StructPart* q = before.part(p.name);
        if (!q) {
            out.push_back("part " + quoted(p.name) + " added (x" + std::to_string(p.count) + ")");
            continue;
        }
        if (q->count != p.count) out.push_back("part " + quoted(p.name) + ": count " + std::to_string(q->count) + " -> " + std::to_string(p.count));
        if (q->inferred != p.inferred) out.push_back("part " + quoted(p.name) + ": " + (p.inferred ? "seen -> inferred" : "inferred -> seen"));
        if (q->role != p.role && !p.role.empty()) out.push_back("part " + quoted(p.name) + ": role -> " + p.role);
    }
    for (const StructPart& q : before.parts)
        if (!after.part(q.name)) out.push_back("part " + quoted(q.name) + " dropped");
    std::set<std::string> was, now;
    for (const StructRelation& r : before.relations) was.insert(relationWords(r));
    for (const StructRelation& r : after.relations) now.insert(relationWords(r));
    for (const std::string& r : now)
        if (!was.count(r)) out.push_back("relation added: " + r);
    for (const std::string& r : was)
        if (!now.count(r)) out.push_back("relation dropped: " + r);
    return out;
}

// ---- objects and parts

std::vector<std::string> partsOfObject(const Object& o)
{
    std::vector<std::string> out;
    for (const auto& [k, v] : o.userStrings) {
        if (k != kPartKey) continue;
        std::string rest = v;
        size_t at = 0;
        while (at <= rest.size()) {
            const size_t semi = rest.find(';', at);
            const std::string one = trim(rest.substr(at, semi == std::string::npos ? std::string::npos : semi - at));
            if (!one.empty() && std::find(out.begin(), out.end(), one) == out.end()) out.push_back(one);
            if (semi == std::string::npos) break;
            at = semi + 1;
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> withObjectParts(std::vector<std::pair<std::string, std::string>> strings,
                                                                 const std::vector<std::string>& parts)
{
    std::erase_if(strings, [](const auto& kv) { return kv.first == kPartKey; });
    std::string v;
    for (const std::string& p : parts) v += (v.empty() ? "" : "; ") + p;
    if (!v.empty()) strings.emplace_back(kPartKey, v);
    return strings;
}

std::string partForName(const PartStructure& s, const std::string& objectName)
{
    const std::string n = lower(trim(objectName));
    if (n.empty()) return {};
    const StructPart* best = nullptr;
    for (const StructPart& p : s.parts) {
        const std::string l = lower(p.name);
        bool fits = n == l;
        if (!fits && n.size() > l.size() && n.compare(0, l.size(), l) == 0) {
            const char c = n[l.size()];
            fits = c == ' ' || c == '_' || c == '-' || c == '#' || c == '.' || std::isdigit(static_cast<unsigned char>(c));
        }
        if (fits && (!best || p.name.size() > best->name.size())) best = &p;
    }
    return best ? best->name : std::string();
}

// ---- the check

std::string StructureCheck::summary() const
{
    std::string s = "structure check: " + std::to_string(relations) + " relation" + (relations == 1 ? "" : "s");
    if (failing == 0) s += relations ? ", all hold" : "";
    else s += ", " + std::to_string(failing) + " do" + (failing == 1 ? "es" : "") + " not hold";
    s += " (within " + num(tol) + ")";
    if (!fails.empty()) {
        s += ": ";
        for (size_t i = 0; i < fails.size() && i < 3; ++i) s += (i ? "; " : "") + fails[i];
        if (fails.size() > 3) s += "; ...";
    }
    if (!counts.empty()) {
        s += ". Counts: ";
        for (size_t i = 0; i < counts.size() && i < 3; ++i) s += (i ? "; " : "") + counts[i];
    }
    return s;
}

StructureCheck checkPartStructure(const PartStructure& s, const PartObjects& objects, double tol)
{
    StructureCheck out;
    out.tol = tol;
    auto of = [&](const std::string& part) -> const std::vector<PartBox>& {
        static const std::vector<PartBox> none;
        const auto it = objects.find(part);
        return it == objects.end() ? none : it->second;
    };
    std::vector<PartBox> all;
    for (const auto& [k, v] : objects) all.insert(all.end(), v.begin(), v.end());
    for (const StructPart& p : s.parts) {
        const auto& objs = of(p.name);
        std::vector<long long> ids;
        for (const PartBox& b : objs) ids.push_back(b.id);
        if (objs.empty()) {
            out.counts.push_back("part " + quoted(p.name) + ": no object is this part (name objects after the part, or list them in its objects)"), ++out.countsOff;
        } else if (int(objs.size()) != p.count) {
            out.counts.push_back("part " + quoted(p.name) + ": " + std::to_string(objs.size()) + " object" + (objs.size() == 1 ? "" : "s") + " (" + idsText(ids) +
                                 ") for a count of " + std::to_string(p.count)),
                ++out.countsOff;
        }
    }
    for (const StructRelation& r : s.relations) {
        ++out.relations;
        const std::string words = relationWords(r);
        std::vector<PartBox> subj;
        for (const std::string& p : r.parts) {
            if ((r.type == "on" || r.type == "attached" || r.type == "inside") && &p != &r.parts.front()) continue;
            const auto& o = of(p);
            subj.insert(subj.end(), o.begin(), o.end());
        }
        auto failed = [&](const std::string& why) {
            ++out.failing;
            out.fails.push_back(words + ": " + why);
        };
        auto held = [&](const std::string& how) { out.holds.push_back(words + ": holds" + (how.empty() ? "" : " (" + how + ")")); };
        if (subj.empty()) {
            failed("no objects to check (no object is " + quoted(r.parts.front()) + ")");
            continue;
        }
        if (r.type == "symmetric") {
            const int k = axisOf(r.spec.str("plane"));
            double at = 0;
            if (const json::Value* a = r.spec.get("at")) at = a->n;
            else if (const json::Value* ab = r.spec.get("about"); ab && ab->isString() && s.part(ab->s) && !of(s.part(ab->s)->name).empty())
                at = centre(unionOf(of(s.part(ab->s)->name)), k);
            else at = centre(unionOf(all), k);
            double worst = 0;
            long long who = 0, partner = 0;
            for (const PartBox& b : subj) {
                double best = 1e300;
                long long bestId = 0;
                for (const PartBox& c : subj) {
                    double d2 = 0;
                    for (int j = 0; j < 3; ++j) {
                        const double m = j == k ? 2 * at - centre(b, j) : centre(b, j);
                        d2 += (m - centre(c, j)) * (m - centre(c, j));
                        d2 += 0.25 * (size(b, j) - size(c, j)) * (size(b, j) - size(c, j));
                    }
                    if (d2 < best) best = d2, bestId = c.id;
                }
                if (std::sqrt(best) > worst) worst = std::sqrt(best), who = b.id, partner = bestId;
            }
            const std::string plane = std::string(k == 0 ? "x" : k == 1 ? "y" : "z") + " = " + num(at);
            if (worst <= tol) held("about " + plane);
            else
                failed("off by " + num(worst) + " about " + plane + ": #" + std::to_string(who) + "'s mirror image is " + num(worst) + " from the nearest object" +
                       (partner && partner != who ? " (#" + std::to_string(partner) + ")" : " (itself)"));
            continue;
        }
        if (r.type == "array") {
            const int want = r.spec.get("count") ? int(std::lround(r.spec.num("count"))) : s.part(r.parts.front())->count;
            double d[3] = {0, 0, 0};
            if (const json::Value* al = r.spec.get("along")) {
                if (al->isString()) d[axisOf(al->s)] = 1;
                else
                    for (int j = 0; j < 3; ++j) d[j] = al->items[size_t(j)].n;
            } else {  // the axis the objects spread most along
                const PartBox u = unionOf(subj);
                int k = 0;
                for (int j = 1; j < 3; ++j)
                    if (size(u, j) - 0 > size(u, k)) k = j;
                d[k] = 1;
            }
            const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (double& x : d) x /= len > 0 ? len : 1;
            std::vector<std::pair<double, long long>> t;
            for (const PartBox& b : subj) t.emplace_back(centre(b, 0) * d[0] + centre(b, 1) * d[1] + centre(b, 2) * d[2], b.id);
            std::sort(t.begin(), t.end());
            std::vector<double> gaps;
            for (size_t i = 1; i < t.size(); ++i) gaps.push_back(t[i].first - t[i - 1].first);
            double spacing = r.spec.num("spacing", 0);
            if (spacing <= 0 && !gaps.empty()) {  // the smallest gap that others are whole multiples of
                std::vector<double> g = gaps;
                std::sort(g.begin(), g.end());
                spacing = g[g.size() / 2];
                for (double x : g)
                    if (x > tol && x < spacing * 0.75) spacing = x;
            }
            std::vector<std::string> why;
            if (int(t.size()) != want) {
                std::string where;
                for (size_t i = 0; i < gaps.size() && spacing > tol; ++i) {
                    const int n = int(std::lround(gaps[i] / spacing));
                    if (n >= 2 && std::fabs(gaps[i] - n * spacing) <= std::max(tol, 0.1 * spacing))
                        where += (where.empty() ? "" : ", ") + std::to_string(n - 1) + " missing between #" + std::to_string(t[i - 0].second) + " and #" +
                                 std::to_string(t[i + 1].second);
                }
                why.push_back(std::to_string(t.size()) + " of " + std::to_string(want) +
                              (int(t.size()) < want ? " (" + std::to_string(want - int(t.size())) + " missing" + (where.empty() ? std::string(")") : ": " + where + ")")
                                                    : " (" + std::to_string(int(t.size()) - want) + " too many)"));
            }
            double worst = 0;
            std::string at;
            for (size_t i = 0; i < gaps.size(); ++i) {
                const int n = std::max(1, int(std::lround(gaps[i] / (spacing > 0 ? spacing : 1))));
                const double off = std::fabs(gaps[i] - n * spacing);
                if (off > worst) worst = off, at = "#" + std::to_string(t[i].second) + " to #" + std::to_string(t[i + 1].second) + " is " + num(gaps[i]);
            }
            if (worst > tol) why.push_back("spacing off by " + num(worst) + " (" + at + ", the spacing " + num(spacing) + ")");
            // Off the line: the centres' distance from the line through their mean along d.
            double m[3] = {0, 0, 0};
            for (const PartBox& b : subj)
                for (int j = 0; j < 3; ++j) m[j] += centre(b, j) / double(subj.size());
            double side = 0;
            long long sideId = 0;
            for (const PartBox& b : subj) {
                double v[3], dot = 0;
                for (int j = 0; j < 3; ++j) v[j] = centre(b, j) - m[j], dot += v[j] * d[j];
                double e = 0;
                for (int j = 0; j < 3; ++j) e += (v[j] - dot * d[j]) * (v[j] - dot * d[j]);
                if (std::sqrt(e) > side) side = std::sqrt(e), sideId = b.id;
            }
            if (side > tol) why.push_back("#" + std::to_string(sideId) + " is " + num(side) + " off the array's line");
            if (why.empty()) held(std::to_string(t.size()) + " every " + num(spacing));
            else {
                std::string w;
                for (const std::string& x : why) w += (w.empty() ? "" : "; ") + x;
                failed(w);
            }
            continue;
        }
        const std::vector<PartBox>& other = of(r.parts.size() > 1 ? r.parts[1] : std::string());
        if ((r.type == "on" || r.type == "attached" || r.type == "inside") && other.empty()) {
            failed("no objects to check (no object is " + quoted(r.parts[1]) + ")");
            continue;
        }
        if (r.type == "on") {
            // Each object of the part rests on the other's objects under it, and each of those reaches it.
            double worst = 0;
            std::string at;
            auto pair = [&](const PartBox& a, const PartBox& b) {
                const double gap = a.min[2] - b.max[2];
                if (std::fabs(gap) > worst)
                    worst = std::fabs(gap), at = "#" + std::to_string(a.id) + " is " + num(std::fabs(gap)) + (gap > 0 ? " above" : " into") + " #" + std::to_string(b.id);
            };
            std::string apart;  // an object with nothing of the other part over or under it
            for (const PartBox& a : subj) {
                bool any = false;
                for (const PartBox& b : other)
                    if (overlapsXY(a, b, tol)) pair(a, b), any = true;
                if (!any && apart.empty()) apart = "#" + std::to_string(a.id) + " is over none of " + quoted(r.parts[1]);
            }
            for (const PartBox& b : other) {
                bool any = false;
                for (const PartBox& a : subj) any = any || overlapsXY(a, b, tol);
                if (!any && apart.empty()) apart = "#" + std::to_string(b.id) + " is under none of " + quoted(r.parts[0]);
            }
            if (worst <= tol && apart.empty()) held("");
            else if (worst <= tol) failed(apart);
            else failed("off by " + num(worst) + ": " + at + (apart.empty() ? "" : "; " + apart));
            continue;
        }
        if (r.type == "attached") {
            int ax = -1, sg = 0;
            if (const json::Value* f = r.spec.get("face")) sideOf(f->s, ax, sg);
            double worst = 0;
            std::string at;
            for (const PartBox& a : subj) {
                double best = 1e300;
                long long bid = 0;
                for (const PartBox& b : other) {
                    double g = boxGap(a, b);
                    if (ax >= 0) g = std::max(g, std::fabs(sg > 0 ? a.min[ax] - b.max[ax] : b.min[ax] - a.max[ax]));
                    if (g < best) best = g, bid = b.id;
                }
                if (best > worst) worst = best, at = "#" + std::to_string(a.id) + " is " + num(best) + " from #" + std::to_string(bid);
            }
            if (worst <= tol) held("");
            else failed("off by " + num(worst) + ": " + at);
            continue;
        }
        if (r.type == "inside") {
            const PartBox u = unionOf(other);
            double worst = 0;
            std::string at;
            for (const PartBox& a : subj) {
                double o = 0;
                for (int j = 0; j < 3; ++j) o = std::max({o, u.min[j] - a.min[j], a.max[j] - u.max[j]});
                if (o > worst) worst = o, at = "#" + std::to_string(a.id) + " reaches " + num(o) + " outside";
            }
            if (worst <= tol) held("");
            else failed("off by " + num(worst) + ": " + at);
            continue;
        }
        if (r.type == "aligned") {
            const std::string by = lower(r.spec.str("by"));
            int ax = 0, sg = 0;
            double worst = 0;
            std::string at;
            if (by.rfind("axis_", 0) == 0) {  // the centres on one line along the axis
                const int k = axisOf(by);
                double m[3] = {0, 0, 0};
                for (const PartBox& b : subj)
                    for (int j = 0; j < 3; ++j) m[j] += centre(b, j) / double(subj.size());
                for (const PartBox& b : subj) {
                    double e = 0;
                    for (int j = 0; j < 3; ++j)
                        if (j != k) e += (centre(b, j) - m[j]) * (centre(b, j) - m[j]);
                    if (std::sqrt(e) > worst) worst = std::sqrt(e), at = "#" + std::to_string(b.id) + " is " + num(std::sqrt(e)) + " off the common axis";
                }
            } else {
                auto value = [&](const PartBox& b) {
                    if (by.rfind("center_", 0) == 0) return centre(b, axisOf(by));
                    sideOf(by, ax, sg);
                    return sg > 0 ? b.max[ax] : b.min[ax];
                };
                double lo = 1e300, hi = -1e300;
                long long loId = 0, hiId = 0;
                for (const PartBox& b : subj) {
                    const double v = value(b);
                    if (v < lo) lo = v, loId = b.id;
                    if (v > hi) hi = v, hiId = b.id;
                }
                worst = hi - lo;
                at = "#" + std::to_string(loId) + " at " + num(lo) + ", #" + std::to_string(hiId) + " at " + num(hi);
            }
            if (worst <= tol) held("");
            else failed("off by " + num(worst) + ": " + at);
            continue;
        }
        if (r.type == "same_size") {
            double med[3];
            for (int j = 0; j < 3; ++j) {
                std::vector<double> v;
                for (const PartBox& b : subj) v.push_back(size(b, j));
                std::sort(v.begin(), v.end());
                med[j] = v[v.size() / 2];
            }
            double worst = 0;
            std::string at;
            for (const PartBox& b : subj)
                for (int j = 0; j < 3; ++j)
                    if (std::fabs(size(b, j) - med[j]) > worst)
                        worst = std::fabs(size(b, j) - med[j]),
                        at = "#" + std::to_string(b.id) + " is " + num(size(b, j)) + " in " + std::string(1, char('x' + j)) + " against " + num(med[j]);
            if (worst <= tol) held("");
            else failed("off by " + num(worst) + ": " + at);
            continue;
        }
    }
    // Card 39X: the whole's symmetry, as the structure says it. Every object's mirror image should be another object (or
    // itself); only a clear difference is reported (2% of the whole's size, or the check's tolerance when larger).
    if (s.symmetry.given && s.symmetry.axis >= 0 && !all.empty()) {
        ++out.relations;
        const int k = s.symmetry.axis;
        const PartBox u = unionOf(all);
        const double at = s.symmetry.hasAt ? s.symmetry.at : centre(u, k);
        const double diag = std::sqrt(size(u, 0) * size(u, 0) + size(u, 1) * size(u, 1) + size(u, 2) * size(u, 2));
        const double within = std::max(tol, 0.02 * diag);
        std::map<long long, std::string> partOf;
        for (const auto& [name, boxes] : objects)
            for (const PartBox& b : boxes) partOf.emplace(b.id, name);
        const std::string plane = std::string(k == 0 ? "x" : k == 1 ? "y" : "z") + " = " + num(at);
        std::vector<std::pair<double, std::string>> off;
        for (const PartBox& b : all) {
            double best = 1e300;
            long long bestId = 0;
            for (const PartBox& c : all) {
                double d2 = 0;
                for (int j = 0; j < 3; ++j) {
                    const double m = j == k ? 2 * at - centre(b, j) : centre(b, j);
                    d2 += (m - centre(c, j)) * (m - centre(c, j));
                    d2 += 0.25 * (size(b, j) - size(c, j)) * (size(b, j) - size(c, j));
                }
                if (d2 < best) best = d2, bestId = c.id;
            }
            const double d = std::sqrt(best);
            if (d > within)
                off.emplace_back(d, "#" + std::to_string(b.id) + " (" + (quoted)(partOf[b.id]) + ") has no mirror image: the nearest (#" +
                                        std::to_string(bestId) + ") is " + num(d) + " off");
        }
        const std::string words = "symmetry of the whole (the structure: " + symmetryWords(s.symmetry) + ")";
        if (off.empty()) {
            out.holds.push_back(words + ": holds about " + plane + " (within " + num(within) + ")");
        } else {
            std::sort(off.begin(), off.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::string t;
            for (size_t i = 0; i < off.size() && i < 3; ++i) t += (i ? "; " : "") + off[i].second;
            ++out.failing;
            out.fails.push_back(words + ": the model is not symmetric about " + plane + " (" + std::to_string(off.size()) + " object" +
                                (off.size() == 1 ? "" : "s") + " off by more than " + num(within) + "): " + t +
                                ". Build the other side (Mirror), or, if the image clearly shows the object is not symmetric, say so in the "
                                "structure: \"symmetry\": {\"plane\": \"none\", \"basis\": \"<the evidence>\"}");
        }
    }
    return out;
}

}  // namespace dn

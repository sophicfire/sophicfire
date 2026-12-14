// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 55 (docs/commands/batch55_plan.md): the AI's design loop, the part without Qt (core/DesignLoop.h).
#include "core/DesignLoop.h"
#include "SameRandom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <random>
#include <set>

#include "core/AnalysisCode.h"
#include "core/Measure.h"
#include "core/NamedItems.h"
#include "core/arch/Schedule.h"
#include "core/SubD.h"
#include "core/arch/ArchObject.h"
#include "core/arch/MassBuilding.h"
#include "core/nodes/Expression.h"

namespace dn::designloop {

namespace {

double metre(const Document& doc) { return ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters); }

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

bool fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    if (o.geometry) {
        ON_wString v;
        if (o.geometry->GetUserString(ON_wString(key.c_str()), v)) return ON_String(v).Array() ? std::string(ON_String(v).Array()) : std::string();
    }
    return {};
}

// A closed solid's volume in cubic model units (0 when it is not one).
double solidVolume(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->IsSolid()) return std::abs(brepVolume(*b).value);
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g); e && e->IsSolid()) {
        if (std::unique_ptr<ON_Brep> bb(e->BrepForm()); bb) return std::abs(brepVolume(*bb).value);
        return 0;
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(&g); m && m->IsClosed()) return std::abs(meshVolume(*m));
    if (const ON_SubD* sd = ON_SubD::Cast(&g); sd && sd->FaceCount() > 0) {
        const ON_Mesh mesh = subdSurfaceMesh(*sd, 2);
        if (mesh.IsClosed()) return std::abs(meshVolume(mesh));
    }
    return 0;
}

}  // namespace

// ---------------------------------------------------------------- 55A: values and variants

std::string Value::shown() const { return isNumber ? num(number) : text; }

std::string Variant::label() const
{
    std::string s;
    for (const auto& [k, v] : values) s += (s.empty() ? "" : " ") + k + "=" + v.shown();
    return s;
}

const Value* Variant::find(const std::string& name) const
{
    for (const auto& [k, v] : values)
        if (k == name) return &v;
    return nullptr;
}

bool parseParams(const json::Value& params, std::vector<Param>& out, std::string* why)
{
    out.clear();
    if (!params.isObject() || params.fields.empty())
        return fail(why, "params is an object of names and their values: {\"w\": [20, 30, 40], \"h\": {\"from\": 10, \"to\": 40, \"steps\": 4}}");
    for (const auto& [name, v] : params.fields) {
        Param p;
        p.name = name;
        if (name.empty() || name.find_first_of("{} \t,") != std::string::npos)
            return fail(why, "params: '" + name + "' is no name a call can read (letters, digits and _; no spaces or braces)");
        if (v.isArray()) {
            for (const json::Value& x : v.items) {
                Value val;
                if (x.isNumber()) val.number = x.n;
                else if (x.isString()) val.isNumber = false, val.text = x.s;
                else if (x.isBool()) val.isNumber = false, val.text = x.b ? "true" : "false";
                else return fail(why, "params." + name + ": each value is a number or a word");
                p.values.push_back(val);
            }
        } else if (v.isObject()) {
            const json::Value* from = v.get("from");
            const json::Value* to = v.get("to");
            if (!from || !to || !from->isNumber() || !to->isNumber()) return fail(why, "params." + name + ": a range is {\"from\": a, \"to\": b, \"steps\": n} (or \"step\": s)");
            int steps = int(v.num("steps", 0));
            const double step = v.num("step", 0);
            if (steps <= 0 && step > 0) steps = int(std::floor(std::abs(to->n - from->n) / step + 1e-9)) + 1;
            if (steps <= 0) steps = 3;
            if (steps > 50) return fail(why, "params." + name + ": at most 50 values a parameter (" + std::to_string(steps) + " asked)");
            for (int i = 0; i < steps; ++i) {
                Value val;
                val.number = steps == 1 ? from->n : from->n + (to->n - from->n) * double(i) / double(steps - 1);
                if (step > 0) val.number = from->n + (to->n >= from->n ? 1 : -1) * step * i;
                val.number = std::round(val.number * 1e9) / 1e9;
                p.values.push_back(val);
            }
        } else if (v.isNumber() || v.isString()) {
            Value val;
            if (v.isNumber()) val.number = v.n;
            else val.isNumber = false, val.text = v.s;
            p.values.push_back(val);
        } else {
            return fail(why, "params." + name + ": a list of values or a range {\"from\", \"to\", \"steps\"}");
        }
        if (p.values.empty()) return fail(why, "params." + name + " has no values");
        out.push_back(std::move(p));
    }
    return true;
}

bool variants(const std::vector<Param>& params, const std::string& mode, int count, unsigned seed, const json::Value* list, int cap,
              std::vector<Variant>& out, int* total, std::string* why)
{
    out.clear();
    if (total) *total = 0;
    cap = std::max(1, cap);
    if (mode == "list") {
        if (!list || !list->isArray() || list->items.empty())
            return fail(why, "mode=list takes variants=[{\"w\": 20, \"h\": 30}, ...], each variant's values");
        if (total) *total = int(list->items.size());
        for (const json::Value& item : list->items) {
            if (!item.isObject()) return fail(why, "variants: each is an object of names and values");
            Variant v;
            for (const auto& [k, x] : item.fields) {
                Value val;
                if (x.isNumber()) val.number = x.n;
                else if (x.isString()) val.isNumber = false, val.text = x.s;
                else if (x.isBool()) val.isNumber = false, val.text = x.b ? "true" : "false";
                else return fail(why, "variants: " + k + " is a number or a word");
                v.values.emplace_back(k, val);
            }
            if (int(out.size()) >= cap) break;
            v.id = int(out.size()) + 1;
            out.push_back(std::move(v));
        }
        return true;
    }
    if (params.empty()) return fail(why, "give params (the names and their values) or mode=list with variants=[...]");
    double combos = 1;
    for (const Param& p : params) combos *= double(p.values.size());
    if (total) *total = combos > 1e9 ? 1000000000 : int(combos);
    auto make = [&](long long index) {
        Variant v;
        // the first parameter changes slowest
        std::vector<size_t> at(params.size());
        for (size_t i = params.size(); i-- > 0;) {
            const long long n = (long long)params[i].values.size();
            at[i] = size_t(index % n);
            index /= n;
        }
        for (size_t i = 0; i < params.size(); ++i) v.values.emplace_back(params[i].name, params[i].values[at[i]]);
        return v;
    };
    if (mode == "grid" || mode.empty()) {
        const long long n = std::min<long long>((long long)combos, cap);
        for (long long i = 0; i < n; ++i) {
            Variant v = make(i);
            v.id = int(i) + 1;
            out.push_back(std::move(v));
        }
        return true;
    }
    if (mode == "random") {
        const long long all = (long long)std::min(combos, 1e9);
        const long long n = std::min<long long>({all, (long long)std::max(1, count), (long long)cap});
        std::mt19937_64 rng(seed);
        std::set<long long> picked;
        std::vector<long long> order;
        if (all <= 100000) {
            std::vector<long long> idx(static_cast<size_t>(all));
            std::iota(idx.begin(), idx.end(), 0LL);
            dn::sameShuffle(idx.begin(), idx.end(), rng);
            order.assign(idx.begin(), idx.begin() + n);
        } else {
            dn::UniformInt d(0, all - 1);
            while ((long long)order.size() < n)
                if (const long long k = d(rng); picked.insert(k).second) order.push_back(k);
        }
        for (long long k : order) {
            Variant v = make(k);
            v.id = int(out.size()) + 1;
            out.push_back(std::move(v));
        }
        return true;
    }
    return fail(why, "mode is grid (every combination), random (count= drawn) or list (variants=[...])");
}

namespace {

// One "{expr}" worked out: its number, or the word when the expression is a word parameter's name.
bool evaluate(const std::string& expr, const Variant& v, Value& out, std::string* why)
{
    std::string e = expr;
    e.erase(0, e.find_first_not_of(" \t"));
    e.erase(e.find_last_not_of(" \t") + 1);
    if (const Value* w = v.find(e)) {
        out = *w;
        return true;
    }
    std::map<std::string, double> vars;
    for (const auto& [k, x] : v.values)
        if (x.isNumber) vars[k] = x.number;
    std::string w;
    const auto r = nodes::evaluateExpression(e, vars, &w);
    if (!r) {
        for (const std::string& n : nodes::expressionNames(e))
            if (const Value* x = v.find(n); x && !x->isNumber) return fail(why, "{" + expr + "}: " + n + " is a word (" + x->text + "), not a number");
        return fail(why, "{" + expr + "}: " + w);
    }
    if (!std::isfinite(*r)) return fail(why, "{" + expr + "} is not a finite number");
    out = Value{};
    out.number = std::round(*r * 1e9) / 1e9;
    return true;
}

bool substituteText(const std::string& in, const Variant& v, json::Value& out, std::string* why)
{
    // the whole string one expression: its number (or word) as it is
    if (in.size() >= 3 && in.front() == '{' && in.back() == '}' && in[1] != '{' && in.find('{', 1) == std::string::npos) {
        Value x;
        if (!evaluate(in.substr(1, in.size() - 2), v, x, why)) return false;
        out = x.isNumber ? json::Value::number(x.number) : json::Value::string(x.text);
        return true;
    }
    std::string s;
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '{' && i + 1 < in.size() && in[i + 1] == '{') {
            s += '{', ++i;
            continue;
        }
        if (c == '}' && i + 1 < in.size() && in[i + 1] == '}') {
            s += '}', ++i;
            continue;
        }
        if (c != '{') {
            s += c;
            continue;
        }
        const size_t end = in.find('}', i + 1);
        if (end == std::string::npos) return fail(why, "'" + in + "': a '{' without its '}'");
        Value x;
        if (!evaluate(in.substr(i + 1, end - i - 1), v, x, why)) return false;
        s += x.shown();
        i = end;
    }
    out = json::Value::string(s);
    return true;
}

bool substituteAt(const json::Value& in, const Variant& v, json::Value& out, const std::string& where, std::string* why)
{
    switch (in.kind) {
    case json::Value::Kind::String: {
        std::string w;
        if (!substituteText(in.s, v, out, &w)) return fail(why, where + ": " + w);
        return true;
    }
    case json::Value::Kind::Array:
        out = json::Value::array();
        for (size_t i = 0; i < in.items.size(); ++i) {
            json::Value x;
            if (!substituteAt(in.items[i], v, x, where + "[" + std::to_string(i) + "]", why)) return false;
            out.push(std::move(x));
        }
        return true;
    case json::Value::Kind::Object:
        out = json::Value::object();
        for (const auto& [k, x] : in.fields) {
            json::Value y;
            if (!substituteAt(x, v, y, where.empty() ? k : where + "." + k, why)) return false;
            out.fields.emplace_back(k, std::move(y));
        }
        return true;
    default:
        out = in;
        return true;
    }
}

}  // namespace

bool substitute(const json::Value& in, const Variant& v, json::Value& out, std::string* why)
{
    return substituteAt(in, v, out, "calls", why);
}

// ---------------------------------------------------------------- measuring

std::vector<ObjectId> madeMasses(const Document& doc, const std::vector<ObjectId>& made)
{
    std::vector<ObjectId> out;
    for (ObjectId id : made) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry || !ON_UuidIsNil(o->space)) continue;
        if (arch::isArch(*o) || !arch::massbuilding::isMass(*o)) continue;
        if (!userString(*o, "mass.building.run").empty()) continue;  // a building's piece, floor or structure
        out.push_back(id);
    }
    return out;
}

std::map<std::string, double> basicNumbers(const Document& doc, const std::vector<ObjectId>& made)
{
    std::map<std::string, double> m;
    const double M = metre(doc);
    const std::vector<ObjectId> masses = madeMasses(doc, made);
    m["objects"] = double(made.size());
    m["masses"] = double(masses.size());
    ON_BoundingBox box;
    double vol = 0;
    for (ObjectId id : masses)
        if (const Object* o = doc.find(id)) {
            vol += solidVolume(*o->geometry);
            box.Union(o->geometry->BoundingBox());
        }
    if (!box.IsValid())  // no mass: what was made and is shown
        for (ObjectId id : made)
            if (const Object* o = doc.find(id); o && o->geometry && doc.isVisible(*o)) box.Union(o->geometry->BoundingBox());
    m["volume"] = vol * M * M * M;
    m["height"] = box.IsValid() ? (box.m_max.z - box.m_min.z) * M : 0;
    return m;
}

DiagramStep capture(const Document& doc, const std::vector<ObjectId>& made, const std::string& draw)
{
    const std::set<ObjectId> mine(made.begin(), made.end());
    std::set<ObjectId> drawn;
    if (draw == "masses") {
        for (ObjectId id : madeMasses(doc, made)) drawn.insert(id);
        if (drawn.empty()) drawn = mine;
    } else {
        for (ObjectId id : made)
            if (const Object* o = doc.find(id); o && o->geometry && doc.isVisible(*o)) drawn.insert(id);
    }
    std::vector<ObjectId> ids(drawn.begin(), drawn.end());
    for (const Object& o : doc.objects())
        if (o.geometry && ON_UuidIsNil(o.space) && !mine.count(o.id) && doc.isVisible(o)) ids.push_back(o.id);
    DiagramStep step = ids.empty() ? DiagramStep{} : diagramStepFromDocument(doc, ids, {}, {});
    step.legend = false;
    for (DiagramObject& d : step.objects)
        if (!mine.count(d.id) && (d.role.empty() || d.role.rfind("program:", 0) == 0)) d.role = "context";
    return step;
}

// ---------------------------------------------------------------- results

std::string numberText(double v)
{
    if (!std::isfinite(v)) return "-";
    const double a = std::abs(v);
    char b[64];
    if (a >= 1000) {
        std::snprintf(b, sizeof b, "%.0f", v);
        std::string s = b, out;
        const size_t start = s[0] == '-' ? 1 : 0;
        for (size_t i = 0; i < s.size(); ++i) {
            if (i > start && (s.size() - i) % 3 == 0) out += ' ';
            out += s[i];
        }
        return out;
    }
    if (a >= 100) std::snprintf(b, sizeof b, "%.0f", v);
    else if (a >= 10) std::snprintf(b, sizeof b, "%.1f", v);
    else if (a >= 1) std::snprintf(b, sizeof b, "%.2f", v);
    else std::snprintf(b, sizeof b, "%.3g", v);
    std::string s = b;
    if (s.find('.') != std::string::npos && s.find('e') == std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

// ---------------------------------------------------------------- 55B: metrics

bool parseSun(const json::Value& v, SunOptions& o, std::string* why)
{
    if (v.isNull()) return true;
    if (!v.isObject()) return fail(why, "sun is an object: {\"latitude\": 31.2, \"longitude\": 121.5, \"time_zone\": 8, \"month\": 1, \"day\": 20, \"required\": 2}");
    for (const auto& [k, x] : v.fields) {
        if (!x.isNumber()) return fail(why, "sun." + k + " is a number");
        if (k == "latitude") o.latitude = x.n;
        else if (k == "longitude") o.longitude = x.n;
        else if (k == "time_zone") o.timeZone = x.n;
        else if (k == "month") o.month = std::clamp(int(x.n), 1, 12);
        else if (k == "day") o.day = std::clamp(int(x.n), 1, 31);
        else if (k == "start") o.start = x.n;
        else if (k == "end") o.end = x.n;
        else if (k == "required") o.required = x.n;
        else if (k == "patch") o.patch = std::clamp(x.n, 0.5, 50.0);
        else return fail(why, "sun has no " + k + " (latitude, longitude, time_zone, month, day, start, end, required, patch)");
    }
    if (std::abs(o.latitude) > 90) return fail(why, "sun.latitude is between -90 and 90");
    return true;
}

const std::vector<std::string>& documentMetrics()
{
    static const std::vector<std::string> m = {"gfa",      "floors",      "footprint", "far",     "coverage", "height", "volume",
                                               "envelope", "compactness", "masses",    "objects", "sun",      "sun_ok"};
    return m;
}

bool isDocumentMetric(const std::string& name)
{
    const auto& m = documentMetrics();
    return std::find(m.begin(), m.end(), name) != m.end();
}

std::string metricUnit(const std::string& n)
{
    if (n == "gfa" || n == "footprint" || n == "envelope") return "m2";
    if (n == "height") return "m";
    if (n == "volume") return "m3";
    if (n == "compactness") return "1/m";
    if (n == "sun") return "h";
    if (n == "coverage" || n == "sun_ok") return "%";
    return {};
}

std::map<std::string, double> measure(const Document& doc, const std::vector<ObjectId>& made, const std::vector<std::string>& wanted,
                                      const SunOptions& sun, std::vector<std::string>* notes)
{
    auto want = [&](const std::string& n) { return std::find(wanted.begin(), wanted.end(), n) != wanted.end(); };
    auto note = [&](const std::string& s) {
        if (notes) notes->push_back(s);
    };
    std::map<std::string, double> m = basicNumbers(doc, made);
    const double M = metre(doc);
    const std::vector<ObjectId> masses = madeMasses(doc, made);
    std::vector<std::shared_ptr<const ON_Geometry>> massGeo;
    for (ObjectId id : masses)
        if (const Object* o = doc.find(id)) massGeo.push_back(o->geometry);
    const double storey = 3.2;  // metres, for an estimate
    if (want("gfa") || want("floors") || want("footprint") || want("far") || want("coverage")) {
        const std::set<ObjectId> mine(made.begin(), made.end());
        const auto t = arch::schedule::compute(doc, [&](const Object& o) { return mine.count(o.id) > 0; });
        double gfa = t.gfa, footprint = t.footprint;
        double floors = double(t.floors.size());
        if (gfa <= 0 && m["volume"] > 0) {
            const double h = std::max(storey, m["height"]);
            floors = std::max(1.0, std::round(h / storey));
            footprint = m["volume"] / h;
            gfa = footprint * floors;
            note("gfa, floors and footprint estimated from the masses (" + numberText(storey) + " m a storey; BuildingFromMass Floors=Yes counts them)");
        }
        m["gfa"] = gfa, m["floors"] = floors, m["footprint"] = footprint;
        if (t.site && *t.site > 0) {
            m["far"] = gfa / *t.site;
            m["coverage"] = 100 * footprint / *t.site;
        } else if (want("far") || want("coverage")) {
            note("far and coverage need a site (a closed curve or plate named Site, or role lot; schedule op=set site=)");
        }
    }
    if (want("envelope") || want("compactness") || want("sun") || want("sun_ok")) {
        double patch = sun.patch / M;
        FacadePatches fp = facadePatches(massGeo, patch);
        double envelope = 0;
        for (const auto& r : fp.rings) {
            ON_3dVector a = ON_3dVector::ZeroVector;
            for (size_t i = 0; i < r.size(); ++i) a += ON_CrossProduct(ON_3dVector(r[i]), ON_3dVector(r[(i + 1) % r.size()]));
            envelope += a.Length() / 2;
        }
        m["envelope"] = envelope * M * M;
        if (m["volume"] > 0) m["compactness"] = m["envelope"] / m["volume"];
        if (massGeo.empty()) note("envelope, compactness and sun need masses (closed solids) among what the variant made");
        if ((want("sun") || want("sun_ok")) && !massGeo.empty()) {
            std::vector<ON_3dPoint> pts;
            std::vector<ON_3dVector> ns;
            for (size_t i = 0; i < fp.centres.size(); ++i)
                if (std::abs(fp.normals[i].z) < 0.5) pts.push_back(fp.centres[i]), ns.push_back(fp.normals[i]);
            // at most about 4000 points: every k-th
            const size_t k = std::max<size_t>(1, pts.size() / 4000 + 1);
            if (k > 1) {
                std::vector<ON_3dPoint> p2;
                std::vector<ON_3dVector> n2;
                for (size_t i = 0; i < pts.size(); i += k) p2.push_back(pts[i]), n2.push_back(ns[i]);
                pts.swap(p2), ns.swap(n2);
            }
            std::vector<std::shared_ptr<const ON_Geometry>> blockers = massGeo;
            const std::set<ObjectId> mine(made.begin(), made.end());
            for (const Object& o : doc.objects())
                if (o.geometry && ON_UuidIsNil(o.space) && !mine.count(o.id) && doc.isVisible(o) && !arch::isArch(o)) blockers.push_back(o.geometry);
            SunlightParams sp;
            sp.latitude = sun.latitude, sp.longitude = sun.longitude, sp.timeZone = sun.timeZone;
            sp.month = sun.month, sp.day = sun.day, sp.start = sun.start, sp.end = sun.end, sp.required = sun.required;
            sp.metersPerUnit = M;
            const std::vector<double> hours = sunlightHoursAtPoints(pts, ns, blockers, sp);
            double sum = 0;
            int ok = 0;
            for (double h : hours) sum += h, ok += h + 1e-9 >= sun.required ? 1 : 0;
            m["sun"] = hours.empty() ? 0 : sum / double(hours.size());
            m["sun_ok"] = hours.empty() ? 0 : 100.0 * ok / double(hours.size());
        }
    }
    return m;
}

// ---------------------------------------------------------------- 55B: scoring

std::string ScoreItem::text() const
{
    std::string s = metric;
    if (weight > 0) {
        if (goal == "target") s += " near " + numberText(target);
        else if (goal == "range") s += " within " + numberText(lo) + ".." + numberText(hi);
        else s += " " + goal;
        if (std::abs(weight - 1) > 1e-9) s += " x" + numberText(weight);
    }
    if (limitLo && limitHi) s += (weight > 0 ? ", " : " ") + std::string("between ") + numberText(*limitLo) + " and " + numberText(*limitHi);
    else if (limitLo) s += (weight > 0 ? ", " : " ") + std::string("at least ") + numberText(*limitLo);
    else if (limitHi) s += (weight > 0 ? ", " : " ") + std::string("at most ") + numberText(*limitHi);
    return s;
}

bool parseScore(const json::Value& v, std::vector<ScoreItem>& out, std::string* why)
{
    out.clear();
    if (v.isNull()) return true;
    if (!v.isArray()) return fail(why, "score is a list: [{\"metric\": \"gfa\", \"goal\": \"max\", \"weight\": 2}, {\"metric\": \"far\", \"limit\": [null, 3.2]}]");
    for (size_t i = 0; i < v.items.size(); ++i) {
        const json::Value& x = v.items[i];
        const std::string at = "score[" + std::to_string(i) + "]";
        if (!x.isObject()) return fail(why, at + " is an object with metric, goal, weight, target, range, limit");
        ScoreItem it;
        it.metric = x.str("metric");
        if (it.metric.empty()) return fail(why, at + ": metric is the metric's name (gfa, height, sun, check:curved, or a name given in metrics)");
        for (const auto& [k, y] : x.fields)
            if (k != "metric" && k != "goal" && k != "weight" && k != "target" && k != "range" && k != "limit")
                return fail(why, at + " has no " + k + " (metric, goal, weight, target, range, limit)");
        const bool limitOnly = !x.get("goal") && x.get("limit");
        it.goal = x.str("goal", "max");
        if (it.goal != "max" && it.goal != "min" && it.goal != "target" && it.goal != "range") return fail(why, at + ": goal is max, min, target or range");
        it.weight = limitOnly && !x.get("weight") ? 0 : x.num("weight", 1);
        if (it.weight < 0) return fail(why, at + ": weight is 0 or more");
        if (it.goal == "target") {
            const json::Value* t = x.get("target");
            if (!t || !t->isNumber()) return fail(why, at + ": goal target needs target= a number");
            it.target = t->n;
        }
        if (it.goal == "range") {
            const json::Value* r = x.get("range");
            if (!r || !r->isArray() || r->items.size() != 2 || !r->items[0].isNumber() || !r->items[1].isNumber())
                return fail(why, at + ": goal range needs range=[low, high]");
            it.lo = std::min(r->items[0].n, r->items[1].n), it.hi = std::max(r->items[0].n, r->items[1].n);
        }
        if (const json::Value* l = x.get("limit")) {
            if (!l->isArray() || l->items.size() != 2) return fail(why, at + ": limit is [least, most], null for no bound");
            if (l->items[0].isNumber()) it.limitLo = l->items[0].n;
            if (l->items[1].isNumber()) it.limitHi = l->items[1].n;
            if (!it.limitLo && !it.limitHi) return fail(why, at + ": limit [null, null] limits nothing");
        }
        out.push_back(it);
    }
    return true;
}

std::vector<std::string> metricsNeeded(const std::vector<std::string>& metrics, const std::vector<ScoreItem>& items)
{
    std::vector<std::string> out;
    auto add = [&](const std::string& n) {
        if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    };
    for (const auto& m : metrics) add(m);
    for (const auto& i : items) add(i.metric);
    return out;
}

std::vector<Ranked> rank(const std::vector<Result>& results, const std::vector<ScoreItem>& items)
{
    std::vector<Ranked> out(results.size());
    double wsum = 0;
    for (const auto& it : items) wsum += it.weight;
    // each wish's range over the built variants
    std::vector<double> lo(items.size(), 1e300), hi(items.size(), -1e300), far(items.size(), 0);
    auto valueOf = [&](const Result& r, const std::string& m) -> std::optional<double> {
        const auto f = r.metrics.find(m);
        if (f == r.metrics.end() || !std::isfinite(f->second)) return std::nullopt;
        return f->second;
    };
    auto distance = [&](const ScoreItem& it, double v) {
        if (it.goal == "target") return std::abs(v - it.target);
        if (it.goal == "range") return v < it.lo ? it.lo - v : v > it.hi ? v - it.hi : 0.0;
        return 0.0;
    };
    for (size_t k = 0; k < items.size(); ++k)
        for (const Result& r : results)
            if (r.ok)
                if (auto v = valueOf(r, items[k].metric)) {
                    lo[k] = std::min(lo[k], *v), hi[k] = std::max(hi[k], *v);
                    far[k] = std::max(far[k], distance(items[k], *v));
                }
    for (size_t i = 0; i < results.size(); ++i) {
        Ranked& rk = out[i];
        rk.index = int(i);
        const Result& r = results[i];
        if (!r.ok) {
            rk.within = false;
            continue;
        }
        double total = 0;
        for (size_t k = 0; k < items.size(); ++k) {
            const ScoreItem& it = items[k];
            const auto v = valueOf(r, it.metric);
            if (v) {
                if (it.limitLo && *v < *it.limitLo - 1e-9)
                    rk.within = false, rk.over.push_back(it.metric + " " + numberText(*v) + ", under " + numberText(*it.limitLo) + " by " + numberText(*it.limitLo - *v));
                if (it.limitHi && *v > *it.limitHi + 1e-9)
                    rk.within = false, rk.over.push_back(it.metric + " " + numberText(*v) + ", over " + numberText(*it.limitHi) + " by " + numberText(*v - *it.limitHi));
            } else if (it.limitLo || it.limitHi) {
                rk.within = false, rk.over.push_back(it.metric + " not measured");
            }
            if (it.weight <= 0 || wsum <= 0) continue;
            double d = 0;
            if (v) {
                if (it.goal == "max") d = hi[k] - lo[k] > 1e-12 ? (*v - lo[k]) / (hi[k] - lo[k]) : 1;
                else if (it.goal == "min") d = hi[k] - lo[k] > 1e-12 ? (hi[k] - *v) / (hi[k] - lo[k]) : 1;
                else d = far[k] > 1e-12 ? 1 - distance(it, *v) / far[k] : 1;
            }
            const double pts = 100 * it.weight * d / wsum;
            rk.parts.emplace_back(it.metric, pts);
            total += pts;
        }
        rk.score = wsum > 0 ? total : 0;
    }
    std::vector<Ranked> order = out;
    std::stable_sort(order.begin(), order.end(), [&](const Ranked& a, const Ranked& b) {
        const bool aok = results[size_t(a.index)].ok, bok = results[size_t(b.index)].ok;
        if (aok != bok) return aok;
        if (a.within != b.within) return a.within;
        return a.score > b.score + 1e-9;
    });
    int n = 0;
    for (Ranked& r : order)
        if (results[size_t(r.index)].ok) r.rank = ++n;
    return order;
}

std::string whyFirst(const std::vector<Result>& results, const std::vector<Ranked>& ranked, const std::vector<ScoreItem>& items)
{
    if (ranked.empty() || ranked[0].rank != 1) return "No variant was built.";
    auto name = [&](const Ranked& r) {
        char b[16];
        std::snprintf(b, sizeof b, "V%02d", results[size_t(r.index)].variant.id);
        return std::string(b);
    };
    auto valueText = [&](const Ranked& r, const std::string& m) {
        const auto& mm = results[size_t(r.index)].metrics;
        const auto f = mm.find(m);
        if (f == mm.end()) return std::string("-");
        const std::string u = metricUnit(m);
        return numberText(f->second) + (u.empty() ? "" : " " + u);
    };
    const Ranked& a = ranked[0];
    std::string s = name(a) + " (" + results[size_t(a.index)].variant.label() + ") is first with " + numberText(a.score);
    std::vector<std::pair<std::string, double>> parts = a.parts;
    std::sort(parts.begin(), parts.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    if (!parts.empty()) {
        s += ": ";
        for (size_t i = 0; i < parts.size() && i < 3; ++i)
            s += (i ? ", " : "") + parts[i].first + " " + valueText(a, parts[i].first) + " (+" + numberText(parts[i].second) + ")";
    }
    if (!a.within) s += "; but no variant holds every limit (" + a.over.front() + ")";
    s += ".";
    if (ranked.size() > 1 && ranked[1].rank == 2) {
        const Ranked& b = ranked[1];
        s += " " + name(b) + " next with " + numberText(b.score);
        // where the second loses most
        std::string lose;
        double worst = 0;
        for (const auto& [m, p] : a.parts)
            for (const auto& [m2, p2] : b.parts)
                if (m == m2 && p - p2 > worst) worst = p - p2, lose = m;
        if (!lose.empty()) s += ", behind on " + lose + " (" + valueText(b, lose) + " against " + valueText(a, lose) + ")";
        s += ".";
    }
    int over = 0;
    for (const Ranked& r : ranked) over += results[size_t(r.index)].ok && !r.within ? 1 : 0;
    if (over) s += " " + std::to_string(over) + " over a limit, ranked after the rest.";
    (void)items;
    return s;
}

// ---------------------------------------------------------------- 55C: the table and the sheet

std::string variantName(int id)
{
    char b[16];
    std::snprintf(b, sizeof b, "V%02d", id);
    return b;
}

Table table(const std::vector<Param>& params, const std::vector<Result>& results, const std::vector<Ranked>& ranked,
            const std::vector<std::string>& metrics)
{
    Table t;
    t.head = {"rank", "variant"};
    for (const Param& p : params) t.head.push_back(p.name);
    for (const std::string& m : metrics) {
        const std::string u = metricUnit(m);
        t.head.push_back(u.empty() ? m : m + " (" + u + ")");
    }
    t.head.push_back("score");
    t.head.push_back("limits");
    t.head.push_back("build s");
    for (const Ranked& rk : ranked) {
        const Result& r = results[size_t(rk.index)];
        std::vector<std::string> row;
        row.push_back(r.ok ? std::to_string(rk.rank) : "-");
        row.push_back(variantName(r.variant.id));
        for (const Param& p : params) {
            const Value* v = r.variant.find(p.name);
            row.push_back(v ? v->shown() : "-");
        }
        for (const std::string& m : metrics) {
            const auto f = r.metrics.find(m);
            row.push_back(!r.ok || f == r.metrics.end() ? "-" : numberText(f->second));
        }
        row.push_back(r.ok ? numberText(rk.score) : "-");
        if (!r.ok) row.push_back("failed: " + r.error);
        else if (rk.over.empty()) row.push_back("ok");
        else {
            std::string o = "over: ";
            for (size_t i = 0; i < rk.over.size(); ++i) o += (i ? "; " : "") + rk.over[i];
            row.push_back(o);
        }
        char b[32];
        std::snprintf(b, sizeof b, "%.2f", r.buildSeconds);
        row.push_back(b);
        t.rows.push_back(std::move(row));
    }
    return t;
}

std::string tableText(const Table& t)
{
    auto line = [](const std::vector<std::string>& r) {
        std::string s;
        for (size_t i = 0; i < r.size(); ++i) s += (i ? " | " : "") + r[i];
        return s;
    };
    std::string s = line(t.head);
    for (const auto& r : t.rows) s += "\n" + line(r);
    return s;
}

std::string tableMarkdown(const Table& t)
{
    auto cell = [](std::string c) {
        for (size_t at; (at = c.find('|')) != std::string::npos;) c.replace(at, 1, "/");
        return c;
    };
    auto line = [&](const std::vector<std::string>& r) {
        std::string s = "|";
        for (const auto& c : r) s += " " + cell(c) + " |";
        return s;
    };
    std::string s = line(t.head) + "\n|";
    for (size_t i = 0; i < t.head.size(); ++i) s += i < 2 ? " --- |" : " ---: |";
    for (const auto& r : t.rows) s += "\n" + line(r);
    return s;
}

std::string tableCsv(const Table& t)
{
    auto cell = [](const std::string& c) {
        if (c.find_first_of(",\"\n") == std::string::npos) return c;
        std::string q = "\"";
        for (char ch : c) q += ch == '"' ? std::string("\"\"") : std::string(1, ch);
        return q + "\"";
    };
    auto line = [&](const std::vector<std::string>& r) {
        std::string s;
        for (size_t i = 0; i < r.size(); ++i) s += (i ? "," : "") + cell(r[i]);
        return s;
    };
    std::string s = line(t.head);
    for (const auto& r : t.rows) s += "\n" + line(r);
    return s + "\n";
}

DiagramRequest sheetRequest(std::vector<DiagramStep> tiles, double metersPerUnit, bool plan, int columns)
{
    DiagramRequest rq;
    rq.metersPerUnit = metersPerUnit;
    if (plan) rq.view.kind = DiagramViewKind::Plan;
    double ground = 1e300;
    for (const DiagramStep& s : tiles)
        for (const DiagramObject& o : s.objects)
            if (o.geometry && o.role != "context") {
                const ON_BoundingBox b = o.geometry->BoundingBox();
                if (b.IsValid()) ground = std::min(ground, b.m_min.z);
            }
    if (ground < 1e299) rq.ground = ground;
    const int n = int(tiles.size());
    for (int i = 0; i < n; ++i) tiles[size_t(i)].number = i + 1, tiles[size_t(i)].legend = false;
    rq.steps = std::move(tiles);
    rq.columns = columns > 0 ? columns : n <= 4 ? std::max(1, n) : std::clamp(int(std::ceil(std::sqrt(double(n)))), 1, 6);
    return rq;
}

// ---------------------------------------------------------------- 55D: the record

std::vector<json::Value> records(const Document& doc)
{
    std::vector<json::Value> out;
    bool found = false;
    const std::string text = documentTextValue(doc, kRecordKey, &found);
    if (!found) return out;
    const auto j = json::parse(text);
    if (j && j->isObject())
        if (const json::Value* s = j->get("sweeps"); s && s->isArray()) out = s->items;
    return out;
}

std::string withRecord(const std::string& text, const json::Value& rec)
{
    json::Value root = json::Value::object();
    if (const auto j = json::parse(text); j && j->isObject()) root = *j;
    json::Value list = json::Value::array();
    if (const json::Value* s = root.get("sweeps"); s && s->isArray()) list = *s;
    const std::string name = rec.str("name");
    bool merged = false;
    for (json::Value& r : list.items)
        if (r.str("name") == name) {
            for (const auto& [k, v] : rec.fields) r.set(k, v);
            merged = true;
        }
    if (!merged) list.push(rec);
    root.set("sweeps", list);
    return json::write(root, 1);
}

std::string reportMarkdown(const json::Value& rec)
{
    std::string s = "# " + rec.str("name", "Design loop") + "\n\n";
    if (const std::string b = rec.str("brief"); !b.empty()) s += "**Brief.** " + b + "\n\n";
    if (const std::string p = rec.str("params"); !p.empty()) s += "**What varied.** " + p + "\n\n";
    if (const std::string sc = rec.str("score"); !sc.empty()) s += "**How it was scored.** " + sc + "\n\n";
    if (const std::string w = rec.str("first"); !w.empty()) s += "**The ranking said.** " + w + "\n\n";
    if (const json::Value* t = rec.get("table"); t && t->isObject()) {
        Table tb;
        if (const json::Value* h = t->get("head"))
            for (const auto& x : h->items) tb.head.push_back(x.s);
        if (const json::Value* rows = t->get("rows"))
            for (const auto& r : rows->items) {
                std::vector<std::string> row;
                for (const auto& x : r.items) row.push_back(x.s);
                tb.rows.push_back(std::move(row));
            }
        if (!tb.head.empty()) s += "## Variants\n\n" + tableMarkdown(tb) + "\n\n";
    }
    if (const std::string sh = rec.str("sheet"); !sh.empty()) s += "Contact sheet: `" + sh + "`\n\n";
    const json::Value* chosen = rec.get("chosen");
    if (chosen && chosen->isNumber()) {
        s += "## Chosen: " + variantName(int(chosen->n)) + "\n\n";
        if (const std::string w = rec.str("why"); !w.empty()) s += w + "\n\n";
    }
    if (const json::Value* ag = rec.get("against"); ag && ag->isObject() && !ag->fields.empty()) {
        s += "## Not chosen\n\n";
        for (const auto& [k, v] : ag->fields) s += "- **" + k + "**: " + v.s + "\n";
        s += "\n";
    }
    if (const json::Value* kept = rec.get("kept"); kept && kept->isArray() && !kept->items.empty()) {
        s += "## Kept as design options\n\n";
        for (const auto& k : kept->items)
            s += "- " + variantName(int(k.num("variant"))) + " in " + k.str("group") + " / " + k.str("option") + "\n";
        s += "\n";
    }
    if (const std::string n = rec.str("next"); !n.empty()) s += "## Next\n\n" + n + "\n\n";
    if (const std::string t = rec.str("time"); !t.empty()) s += "_" + t + "_\n";
    return s;
}

}  // namespace dn::designloop

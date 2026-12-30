// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59D: a style's massing.form (MassFlow.h). Our own construction on card 59B's generators.
#include "core/arch/MassFlow.h"
#include "core/SameRandom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <sstream>

#include "core/Boolean.h"
#include "core/FlowForms.h"
#include "core/SubD.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/SubDShape.h"
#include "core/UrbanPlan.h"

namespace dn::arch::mass {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}

ON_2dVector perp(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }

// Degrees clockwise from north (+y) from a compass word or a number.
bool bearingOf(const std::string& t, double& b)
{
    static const std::vector<std::pair<std::string, double>> words{{"n", 0},     {"ne", 45},  {"e", 90},  {"se", 135}, {"s", 180},
                                                                   {"sw", 225},  {"w", 270},  {"nw", 315}, {"north", 0}, {"east", 90},
                                                                   {"south", 180}, {"west", 270}};
    const std::string l = lower(t);
    for (const auto& [w, v] : words)
        if (l == w) return b = v, true;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end && end != t.c_str() && *end == 0) return b = v, true;
    return false;
}
ON_2dVector dirOf(double bearingDeg)
{
    const double a = bearingDeg * kPi / 180;
    return ON_2dVector(std::sin(a), std::cos(a));
}

// A ring with its corners rounded by R (each corner's arc as large as its two sides let it be); corners that hardly
// turn (a sampled curve's points) are left as they are.
Ring roundedRing(const Ring& in, double R, double eps)
{
    Ring r;
    for (const Pt& p : in)
        if (r.empty() || r.back().DistanceTo(p) > eps) r.push_back(p);
    while (r.size() > 2 && r.front().DistanceTo(r.back()) <= eps) r.pop_back();
    const size_t n = r.size();
    if (n < 3 || !(R > eps)) return r;
    Ring out;
    for (size_t i = 0; i < n; ++i) {
        const Pt A = r[(i + n - 1) % n], P = r[i], B = r[(i + 1) % n];
        ON_2dVector d1 = P - A, d2 = B - P;
        const double la = d1.Length(), lb = d2.Length();
        if (!(la > eps && lb > eps)) {
            out.push_back(P);
            continue;
        }
        d1 = d1 / la, d2 = d2 / lb;
        const double turn = std::acos(std::clamp(d1 * d2, -1.0, 1.0));
        if (turn < 12 * kPi / 180) {
            out.push_back(P);
            continue;
        }
        double t = R * std::tan(turn / 2);
        const double tmax = 0.48 * std::min(la, lb);
        double Rr = R;
        if (t > tmax) t = tmax, Rr = t / std::tan(turn / 2);
        const double cross = d1.x * d2.y - d1.y * d2.x;
        const ON_2dVector side = cross > 0 ? perp(d1) : -perp(d1);
        const Pt p1 = P - d1 * t, p2 = P + d2 * t;
        const Pt c = p1 + side * Rr;
        const double a1 = std::atan2(p1.y - c.y, p1.x - c.x);
        const int k = std::max(3, int(std::ceil(turn / (8 * kPi / 180))));
        for (int j = 0; j <= k; ++j) {
            const double a = a1 + (cross > 0 ? 1 : -1) * turn * j / k;
            out.push_back(Pt(c.x + Rr * std::cos(a), c.y + Rr * std::sin(a)));
        }
    }
    return out;
}

std::unique_ptr<ON_Curve> ringCurve(const Ring& r, double z)
{
    ON_Polyline pl;
    for (const Pt& p : r) pl.Append(ON_3dPoint(p.x, p.y, z));
    if (pl.Count() < 3) return nullptr;
    pl.Append(pl[0]);
    return std::make_unique<ON_PolylineCurve>(pl);
}

std::unique_ptr<ON_Brep> boxOf(const ON_3dPoint c[8])
{
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return b && b->IsValid() ? std::move(b) : nullptr;
}

// A ring moved out (d > 0) or in along its own normals (a smooth ring: its points' neighbours give them).
Ring offsetRing(const Ring& r0, double d)
{
    Ring r = r0;
    if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
    Ring out;
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector t = r[(i + 1) % n] - r[(i + n - 1) % n];
        if (!t.Unitize()) continue;
        out.push_back(r[i] + ON_2dVector(t.y, -t.x) * d);
    }
    return out;
}

// A level ring pushed up from z by h: a closed solid (an extrusion's NURBS form).
std::unique_ptr<ON_Brep> plateOf(const Ring& r, double z, double h)
{
    if (r.size() < 3) return nullptr;
    ON_Polyline pl;
    for (const Pt& p : r) pl.Append(ON_3dPoint(p.x, p.y, 0));
    pl.Append(pl[0]);
    ON_Extrusion e;
    if (!e.SetPathAndUp(ON_3dPoint(0, 0, z), ON_3dPoint(0, 0, z + h), ON_3dVector::YAxis)) return nullptr;
    if (!e.SetOuterProfile(new ON_PolylineCurve(pl), true)) return nullptr;
    std::unique_ptr<ON_Brep> b(e.BrepForm());
    return b && b->IsValid() ? std::move(b) : nullptr;
}

double minSide(const Ring& r)
{
    const urban::Obb b = urban::orientedBox(r);
    return 2 * std::min(b.hu, b.hv);
}

}  // namespace

const std::vector<std::string>& flowKinds()
{
    static const std::vector<std::string> v{"flow", "ruled", "blob", "ribbon", "shell", "plate", "crumple", "shards", "capsules", "sweep", "peak", "cluster", "none"};
    return v;
}

bool isFlowKind(const std::string& kind)
{
    const auto& v = flowKinds();
    return std::find(v.begin(), v.end(), lower(kind)) != v.end();
}

void readFlowForm(const dn::json::Value& o, FormSpec& f)
{
    auto nm = [&](const char* k, double& x) {
        if (const auto* v = o.get(k); v && v->isNumber()) x = v->n;
    };
    auto it = [&](const char* k, int& x) {
        if (const auto* v = o.get(k); v && v->isNumber()) x = int(std::lround(v->n));
    };
    if (const auto* v = o.get("kind"); v && v->isString()) f.kind = lower(v->s);
    if (const auto* v = o.get("toward"); v && v->isString()) f.toward = v->s;
    it("sections", f.sections), nm("round", f.round), nm("swell", f.swell), nm("sway", f.sway), nm("waves", f.waves), nm("top", f.top);
    nm("ends", f.ends);  // card 59G
    nm("softness", f.softness), it("blocks", f.blocks), nm("variation", f.variation), nm("amount", f.amount), nm("fold", f.fold);
    nm("billow", f.billow), nm("panel", f.panel), nm("rise", f.rise), nm("edge", f.edge), it("supports", f.supports), nm("nudge", f.nudge);
    nm("thickness", f.thickness), nm("width", f.width), nm("twist", f.twist), it("count", f.count), nm("angle", f.angle);
    nm("overshoot", f.overshoot), nm("size", f.size), it("cores", f.cores), it("seed", f.seed);
}

std::string flowFormText(const FormSpec& f)
{
    if (f.kind.empty()) return "none";
    std::string s = f.kind;
    auto add = [&](const char* k, double v, bool on) {
        if (on) s += std::string(" ") + k + "=" + num(v);
    };
    add("sections", f.sections, f.sections > 0), add("round", f.round, f.round >= 0), add("swell", f.swell, f.swell != 0);
    add("sway", f.sway, f.sway != 0), add("waves", f.waves, f.waves > 0), add("ends", f.ends, f.ends >= 0), add("top", f.top, f.top >= 0);
    add("softness", f.softness, f.softness >= 0);
    add("blocks", f.blocks, f.blocks > 0), add("variation", f.variation, f.variation >= 0), add("amount", f.amount, f.amount >= 0);
    add("fold", f.fold, f.fold >= 0), add("billow", f.billow, f.billow >= 0), add("panel", f.panel, f.panel > 0), add("rise", f.rise, f.rise >= 0);
    add("edge", f.edge, f.edge >= 0), add("supports", f.supports, f.supports > 0), add("nudge", f.nudge, f.nudge >= 0);
    add("thickness", f.thickness, f.thickness >= 0), add("width", f.width, f.width >= 0), add("twist", f.twist, f.twist != 0);
    add("count", f.count, f.count > 0), add("angle", f.angle, f.angle >= 0), add("overshoot", f.overshoot, f.overshoot >= 0);
    add("size", f.size, f.size > 0), add("cores", f.cores, f.cores > 0), add("seed", f.seed, f.seed != 1);
    if (!f.toward.empty()) s += " toward=" + f.toward;
    return s;
}

namespace {

// Card 59E-2: the spec's fields by name, for the one-line text. Lengths (metres in the spec) are marked.
struct FormField {
    const char* key;
    bool length, integer;
    double FormSpec::*d;
    int FormSpec::*i;
};
const std::vector<FormField>& formFields()
{
    static const std::vector<FormField> v = {
        {"sections", false, true, nullptr, &FormSpec::sections}, {"round", true, false, &FormSpec::round, nullptr},
        {"swell", false, false, &FormSpec::swell, nullptr},      {"sway", true, false, &FormSpec::sway, nullptr},
        {"waves", false, false, &FormSpec::waves, nullptr},      {"ends", false, false, &FormSpec::ends, nullptr},
        {"top", false, false, &FormSpec::top, nullptr},
        {"softness", false, false, &FormSpec::softness, nullptr}, {"blocks", false, true, nullptr, &FormSpec::blocks},
        {"variation", false, false, &FormSpec::variation, nullptr}, {"amount", false, false, &FormSpec::amount, nullptr},
        {"fold", false, false, &FormSpec::fold, nullptr},        {"billow", false, false, &FormSpec::billow, nullptr},
        {"panel", true, false, &FormSpec::panel, nullptr},       {"rise", false, false, &FormSpec::rise, nullptr},
        {"edge", false, false, &FormSpec::edge, nullptr},        {"supports", false, true, nullptr, &FormSpec::supports},
        {"nudge", false, false, &FormSpec::nudge, nullptr},      {"thickness", true, false, &FormSpec::thickness, nullptr},
        {"width", false, false, &FormSpec::width, nullptr},      {"twist", false, false, &FormSpec::twist, nullptr},
        {"count", false, true, nullptr, &FormSpec::count},       {"angle", false, false, &FormSpec::angle, nullptr},
        {"overshoot", false, false, &FormSpec::overshoot, nullptr}, {"size", true, false, &FormSpec::size, nullptr},
        {"cores", false, true, nullptr, &FormSpec::cores},       {"seed", false, true, nullptr, &FormSpec::seed},
    };
    return v;
}

std::string plainNumber(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

}  // namespace

std::string flowFormText(const FormSpec& f, double unitsPerMetre)
{
    if (f.kind.empty()) return "none";
    const double M = unitsPerMetre > 0 ? unitsPerMetre : 1;
    const FormSpec unset;
    std::string s = f.kind;
    for (const FormField& k : formFields()) {
        if (k.integer) {
            const int v = f.*(k.i);
            if (v != unset.*(k.i)) s += std::string(" ") + k.key + "=" + std::to_string(v);
        } else {
            const double v = f.*(k.d);
            if (v != unset.*(k.d)) s += std::string(" ") + k.key + "=" + plainNumber(k.length && v > 0 ? v * M : v);
        }
    }
    if (!f.toward.empty()) s += " toward=" + f.toward;
    return s;
}

bool parseFlowForm(const std::string& text, double unitsPerMetre, FormSpec& out, std::string& why)
{
    const double M = unitsPerMetre > 0 ? unitsPerMetre : 1;
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return out = FormSpec{}, true;
    if (text[first] == '{') {
        std::string jwhy;
        const auto v = dn::json::parse(text, &jwhy);
        if (!v || !v->isObject()) return why = "the form is not a valid JSON object: " + jwhy, false;
        FormSpec f;
        readFlowForm(*v, f);
        if (!isFlowKind(f.kind)) return why = "\"" + f.kind + "\" is not a form (" + [] {
            std::string s;
            for (const auto& k : flowKinds()) s += (s.empty() ? "" : ", ") + k;
            return s;
        }() + ")", false;
        if (f.kind == "none") f = FormSpec{};
        return out = f, true;
    }
    // Words: spaces part them; with no spaces, commas.
    std::string t = text.substr(first);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    const bool spaced = t.find(' ') != std::string::npos || t.find('\t') != std::string::npos;
    std::vector<std::string> words;
    std::string cur;
    for (char c : t) {
        if (c == ' ' || c == '\t' || (!spaced && c == ',')) {
            if (!cur.empty()) words.push_back(cur), cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) words.push_back(cur);
    FormSpec f;
    std::string kinds;
    for (const auto& k : flowKinds()) kinds += (kinds.empty() ? "" : ", ") + k;
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i];
        const size_t eq = w.find('=');
        std::string key = lower(eq == std::string::npos ? w : w.substr(0, eq)), val = eq == std::string::npos ? std::string() : w.substr(eq + 1);
        if (eq == std::string::npos) {
            if (i == 0 || f.kind.empty()) {
                if (!isFlowKind(key)) return why = "\"" + w + "\" is not a form (" + kinds + ")", false;
                f.kind = key;
                continue;
            }
            return why = "\"" + w + "\": give the form's values as key=value (round=6000 swell=0.15)", false;
        }
        if (key == "kind") {
            if (!isFlowKind(val)) return why = "\"" + val + "\" is not a form (" + kinds + ")", false;
            f.kind = lower(val);
            continue;
        }
        if (key == "toward") {
            double b = 0;
            if (!bearingOf(val, b)) return why = "toward is a compass word or a bearing (not \"" + val + "\")", false;
            f.toward = val;
            continue;
        }
        const FormField* field = nullptr;
        for (const FormField& k : formFields())
            if (key == k.key) field = &k;
        if (!field) {
            std::string keys = "toward";
            for (const FormField& k : formFields()) keys += std::string(", ") + k.key;
            return why = "the form has no \"" + key + "\" (its values: " + keys + ")", false;
        }
        char* end = nullptr;
        const double v = std::strtod(val.c_str(), &end);
        if (val.empty() || !end || *end != 0 || !std::isfinite(v)) return why = key + " takes a number (not \"" + val + "\")", false;
        if (field->integer) f.*(field->i) = int(std::lround(v));
        else f.*(field->d) = field->length && v > 0 ? v / M : v;
    }
    if (f.kind.empty()) return why = "the form's kind comes first (" + kinds + ")", false;
    if (f.kind == "none") f = FormSpec{};
    out = f;
    return true;
}

bool applyFlowForm(const FormSpec& spec, const Request& rq, const Region& plan, Form& F, std::string& why)
{
    const std::string kind = lower(spec.kind);
    if (kind.empty() || kind == "none") return true;
    if (!isFlowKind(kind)) {
        why = "massing.form: \"" + spec.kind + "\" is not a form (flow, ruled, blob, ribbon, shell, plate, crumple, shards, capsules, sweep, peak, cluster or none)";
        return false;
    }
    if (!F.cellRects.empty()) return why = "massing.form " + kind + " is made over a whole mass, not over pixel cells", false;
    const double m = F.m > 0 ? F.m : 1, tol = F.tol > 0 ? F.tol : 1e-3 * m, eps = 1e-4 * m;
    const double z0 = rq.z0;
    double H = F.height;
    if (!(H > tol)) H = F.levels.empty() ? 10 * m : F.levels.back();
    const urban::Obb box = urban::orientedBox(plan.outer);
    const ON_2dVector U = box.u, V = perp(box.u);
    const double side = 2 * std::min(box.hu, box.hv);
    std::mt19937 rng(unsigned(std::max(0, spec.seed)) * 2654435761u + 17u);
    dn::UniformReal U01(0, 1);
    const double typical = F.storeys > 0 ? H / F.storeys : 3.5 * m;
    // A glass body under a shell or a ribbon holds the ground storey at least (else no storey fits in it).
    const double groundTop = (F.levels.size() > 1 ? F.levels[1] : typical) * 1.05;
    double towardB = -1;
    if (!spec.toward.empty() && !bearingOf(spec.toward, towardB)) return why = "massing.form: toward is a compass word or a bearing (not \"" + spec.toward + "\")", false;

    // A section of the ops' result at height h over the foot (the plan itself when there were no ops).
    auto sectionAt = [&](double h, Ring& out) {
        if (rq.ops.empty()) return out = plan.outer, true;
        Region r;
        if (!F.planAt(z0 + std::clamp(h, 0.01 * H, 0.99 * H), r)) return false;
        out = r.outer;
        return out.size() >= 3;
    };
    // Card 59G: flow's ends= (low at both ends, high in the middle): over that share of the height the sections are
    // drawn in along the plan's long side as a quarter ellipse, so the long elevation is an arch from the ends' height
    // up to a short crest; the short side is drawn in a quarter as much (a rounder crown).
    double endsShare = -1;
    const ON_2dVector longDir = box.hu >= box.hv ? U : V, shortDir = perp(longDir);
    // Flowing sections, lofted into one smooth capped solid.
    auto flowSolid = [&](int count, double R, double swell, double sway, double waves, double topScale, double twistDeg, std::string& w) -> std::unique_ptr<ON_Brep> {
        const int n = std::clamp(count, 2, 12);
        const ON_2dVector swayDir = towardB >= 0 ? dirOf(towardB) : U;
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / (n - 1);
            Ring r;
            if (!sectionAt(t * H, r)) {
                w = "the mass has no section at " + num(t * H / m) + " m";
                return nullptr;
            }
            const Pt c = urban::centroid(r);
            const double s = std::max(0.05, (1 + swell * std::sin(kPi * t)) * (1 + (topScale - 1) * t));
            const ON_2dVector off = swayDir * (sway * m * std::sin(kPi * (waves > 0 ? waves : 1) * t));
            const double a = twistDeg * kPi / 180 * t, ca = std::cos(a), sa = std::sin(a);
            double eL = 1, eS = 1;
            if (endsShare > 0 && endsShare < 1 && t > endsShare) {
                const double q = (t - endsShare) / (1 - endsShare);
                eL = std::max(0.18, std::sqrt(std::max(0.0, 1 - q * q)));
                eS = 1 - 0.25 * (1 - eL);
            }
            for (Pt& p : r) {
                ON_2dVector d = (p - c) * s;
                if (eL < 1) d = longDir * ((d * longDir) * eL) + shortDir * ((d * shortDir) * eS);
                p = c + ON_2dVector(ca * d.x - sa * d.y, sa * d.x + ca * d.y) + off;
            }
            r = roundedRing(r, std::min(R, 0.45 * minSide(r)), eps);
            if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
            auto cv = ringCurve(r, z0 + t * H);
            if (!cv) {
                w = "a section is too small";
                return nullptr;
            }
            curves.push_back(std::move(cv));
        }
        std::vector<const ON_Curve*> cs;
        for (const auto& c : curves) cs.push_back(c.get());
        flow::FlowLoftOptions fo;
        fo.keepOrder = true;
        fo.cap = true;
        flow::FlowLoftResult fr = flow::flowLoft(cs, fo, tol);
        if (!fr.brep) {
            w = fr.error;
            return nullptr;
        }
        if (!fr.capped || !fr.brep->IsSolid()) {
            w = "the flowing form did not close into a solid";
            return nullptr;
        }
        if (fr.quality.selfIntersects) {
            w = "the flowing form crosses itself: " + fr.quality.text();
            return nullptr;
        }
        return std::move(fr.brep);
    };
    auto massPiece = [&](std::unique_ptr<ON_Brep> b, const std::string& k = "mass") {
        Piece p;
        p.brep = std::move(b);
        p.kind = k;
        return p;
    };
    // A glass body under a shell or a ribbon: the plan rounded, shrunk about its middle, this high.
    auto body = [&](double su, double sv, double h, double R) -> std::unique_ptr<ON_Brep> {
        Ring r = plan.outer;
        for (Pt& p : r) {
            const ON_2dVector d = p - box.c;
            p = box.c + U * ((d * U) * su) + V * ((d * V) * sv);
        }
        r = roundedRing(r, std::min(R, 0.45 * minSide(r)), eps);
        if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
        auto a = ringCurve(r, z0), b = ringCurve(r, z0 + h);
        if (!a || !b) return nullptr;
        flow::FlowLoftOptions fo;
        fo.keepOrder = true;
        flow::FlowLoftResult fr = flow::flowLoft({a.get(), b.get()}, fo, tol);
        if (!fr.brep || !fr.capped) return nullptr;
        return std::move(fr.brep);
    };

    // The plan's box cut along its length into a few blocks that differ in width, place and height, made one soft SubD
    // mass (FlowBlob), as a NURBS polysurface in place.
    auto blobSolid = [&](int nb, double soft, std::string& w) -> std::unique_ptr<ON_Brep> {
        const double var = std::clamp(spec.variation >= 0 ? spec.variation : 0.5, 0.0, 1.0);
        std::vector<Block> blocks;
        const double L = 2 * box.hu, seg = L / nb, ov = 0.2 * seg;
        const int tallest = nb / 2;
        for (int i = 0; i < nb; ++i) {
            const double x0 = std::max(-box.hu, -box.hu + i * seg - ov), x1 = std::min(box.hu, -box.hu + (i + 1) * seg + ov);
            const double hw = box.hv * (1 - var * 0.35 * U01(rng));
            const double yc = (box.hv - hw) * (2 * U01(rng) - 1);
            const double h = i == tallest ? H : H * (1 - var * 0.5 * U01(rng));
            Block b;
            b.box = ON_BoundingBox(ON_3dPoint(x0, yc - hw, 0), ON_3dPoint(x1, yc + hw, h));
            blocks.push_back(b);
        }
        flow::BlobOptions bo;
        bo.segments = 2;
        bo.softness = soft;
        bo.quality.samples = 8;  // the guard on a coarse grid: a style's mass, not a surface to build from
        // A very soft blob is the blocks' plain cage as it is (rounder and a little smaller; no fit to the blocks, so no
        // guard rounds, each a SubD made NURBS: tens of seconds).
        if (soft >= 0.75) bo.fitSize = false;
        flow::BlobResult br = flow::flowBlob(blocks, bo, tol);
        if (!br.subd) return w = br.error, nullptr;
        std::string sw;
        auto b = subdToBrep(*br.subd, tol, nullptr, &sw);
        if (!b) return w = "its NURBS form could not be made: " + sw, nullptr;
        ON_Xform rot;
        rot.Rotation(std::atan2(U.y, U.x), ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const ON_Xform mv = ON_Xform::TranslationTransformation(box.c.x, box.c.y, z0);
        b->Transform(mv * rot);
        return b;
    };
    // Card 59D2: solids standing on the ground made one: their feet sunk a little below it, each to its own depth (feet
    // lying in one plane made the union fail to close), united, then cut off at the ground.
    auto unionOnGroundAt = [&](const std::vector<const ON_Brep*>& in, double tol, std::string& w2) -> std::vector<std::unique_ptr<ON_Brep>> {
        std::vector<std::unique_ptr<ON_Brep>> out;
        if (in.size() < 2) {
            w2 = "nothing to join";
            return out;
        }
        BooleanResult u = booleanSets(in, {}, BooleanOp::Union, tol);
        if (!u.error.empty() || u.breps.empty()) {
            w2 = u.error.empty() ? "nothing made" : u.error;
            return out;
        }
        ON_BoundingBox all;
        for (const auto& b : u.breps)
            if (b) all.Union(b->BoundingBox());
        const double pad = all.Diagonal().Length() + m;
        ON_3dPoint c[8] = {ON_3dPoint(all.m_min.x - pad, all.m_min.y - pad, all.m_min.z - pad), ON_3dPoint(all.m_max.x + pad, all.m_min.y - pad, all.m_min.z - pad),
                           ON_3dPoint(all.m_max.x + pad, all.m_max.y + pad, all.m_min.z - pad), ON_3dPoint(all.m_min.x - pad, all.m_max.y + pad, all.m_min.z - pad),
                           ON_3dPoint(all.m_min.x - pad, all.m_min.y - pad, z0),             ON_3dPoint(all.m_max.x + pad, all.m_min.y - pad, z0),
                           ON_3dPoint(all.m_max.x + pad, all.m_max.y + pad, z0),             ON_3dPoint(all.m_min.x - pad, all.m_max.y + pad, z0)};
        auto ground = boxOf(c);
        if (!ground) {
            w2 = "the ground cut could not be made";
            return out;
        }
        std::vector<const ON_Brep*> solids;
        for (const auto& b : u.breps)
            if (b) solids.push_back(b.get());
        BooleanResult d = booleanSets(solids, {ground.get()}, BooleanOp::Difference, tol);
        if (!d.error.empty() || d.breps.empty()) {
            w2 = "cut at the ground: " + (d.error.empty() ? std::string("nothing left") : d.error);
            return out;
        }
        for (auto& b : d.breps)
            if (b) out.push_back(std::move(b));
        return out;
    };
    // Solids of flat faces only (leaning blades) cross in exact lines, so they can be joined to a finer tolerance when the
    // usual one fails: points within ten times it become one, and where two blades meet at a grazing angle the slivers
    // between them are a centimetre or two wide.
    auto unionOnGround = [&](const std::vector<const ON_Brep*>& in, std::string& w2) -> std::vector<std::unique_ptr<ON_Brep>> {
        bool flat = true;
        for (const ON_Brep* b : in)
            for (int i = 0; b && flat && i < b->m_F.Count(); ++i) flat = b->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-4 * tol);
        const WorkedOutCrossings workedOut(flat);
        auto out = unionOnGroundAt(in, tol, w2);
        for (double f : {0.1, 0.01}) {
            if (!out.empty() || !flat || in.size() < 2) break;
            std::string again;
            out = unionOnGroundAt(in, f * tol, again);
        }
        return out;
    };
    // Card 59D2: closed sections (in order) lofted into one capped, smooth solid that does not cross itself.
    auto loftSolid = [&](std::vector<std::unique_ptr<ON_Curve>>& curves, std::string& w2) -> std::unique_ptr<ON_Brep> {
        std::vector<const ON_Curve*> cs;
        for (const auto& c : curves) cs.push_back(c.get());
        flow::FlowLoftOptions fo;
        fo.keepOrder = true;
        fo.cap = true;
        flow::FlowLoftResult fr = flow::flowLoft(cs, fo, tol);
        if (!fr.brep) return w2 = fr.error, nullptr;
        if (!fr.capped || !fr.brep->IsSolid()) return w2 = "it did not close into a solid", nullptr;
        if (fr.quality.selfIntersects) return w2 = "it crosses itself: " + fr.quality.text(), nullptr;
        return std::move(fr.brep);
    };
    // Sweep along the plan's length (59D2): stations across the length, each an arch standing on the ground.
    auto sweepAlong = [&](std::string& w2) -> std::unique_ptr<ON_Brep> {
        const double sgn = towardB >= 0 && dirOf(towardB) * U < 0 ? -1 : 1;
        const double rise = std::clamp(spec.rise >= 0 ? spec.rise : 1.0, 0.2, 1.5) * H;
        const double endH = std::clamp(spec.top >= 0 ? spec.top : 0.7, 0.15, 1.5);
        const double halfW = std::clamp(spec.width >= 0 ? spec.width : 1.0, 0.3, 3.0) * box.hv;
        const double flare = std::clamp(spec.swell != 0 ? spec.swell : 0.35, -0.5, 1.0);
        const double drift = spec.sway != 0 ? spec.sway * m : 0.25 * box.hv;
        const double lean = std::clamp(spec.twist != 0 ? spec.twist : 25.0, -60.0, 60.0) / 60;
        const int ns = std::clamp(spec.sections > 0 ? spec.sections : 9, 5, 12);
        auto smooth = [](double x) {
            x = std::clamp(x, 0.0, 1.0);
            return x * x * (3 - 2 * x);
        };
        // Two surfaces through grids over the same stations (so their shared edges, the foot lines, are one curve): the
        // arch over the top, the floor flat on the ground; the two ends capped flat. (A loft of closed sections refitted
        // each section and left the foot wavy.)
        const int na = 24, nf = 6;
        std::vector<std::vector<ON_3dPoint>> arch(static_cast<size_t>(ns)), floor(static_cast<size_t>(ns));
        for (int i = 0; i < ns; ++i) {
            const double s = double(i) / (ns - 1);
            const double crest = 0.74;
            const double hs = s < crest ? 0.07 + 0.93 * std::pow(smooth(s / crest), 0.8) : 1 + (endH - 1) * smooth((s - crest) / (1 - crest));
            const double h = rise * hs;
            const double wdt = halfW * (1 + flare * (1 - s) * (1 - s));
            const double c = drift * std::sin(kPi * s);
            const double tilt = lean * (2 * s - 1);  // the crest leans one way at the start, the other at the end
            const double x = sgn * box.hu * (2 * s - 1);
            for (int k = 0; k <= na; ++k) {  // the arch: one side up over the crest and down the other
                const double ph = kPi * k / na;
                // The foot stays on a calm line; the crest drifts and leans (the drift grows toward the top).
                const double y = wdt * std::cos(ph) + c * std::sin(ph) * std::sin(ph);
                const double zz = k == 0 || k == na ? 0.0 : h * std::pow(std::sin(ph), 0.5) * (1 + 0.3 * tilt * std::cos(ph));
                const Pt p = box.c + U * x + V * y;
                arch[size_t(i)].push_back(ON_3dPoint(p.x, p.y, z0 + std::max(0.0, zz)));
            }
            for (int k = 0; k <= nf; ++k) {  // the floor, from the arch's start foot to its end foot
                const double y = wdt - 2 * wdt * k / nf;
                const Pt p = box.c + U * x + V * y;
                floor[size_t(i)].push_back(ON_3dPoint(p.x, p.y, z0));
            }
        }
        auto sa = flow::surfaceThroughGrid(arch), sf = flow::surfaceThroughGrid(floor);
        if (!sa || !sf) return w2 = "its surfaces could not be fitted", nullptr;
        std::vector<std::unique_ptr<ON_Brep>> faces;
        for (ON_NurbsSurface* srf : {sa.release(), sf.release()}) {
            auto fb = std::make_unique<ON_Brep>();
            if (!fb->Create(srf)) return delete srf, w2 = "a surface could not be made", nullptr;
            faces.push_back(std::move(fb));
        }
        JoinBrepsResult j = joinBreps({faces[0].get(), faces[1].get()}, tol);
        if (j.breps.size() != 1 || !j.breps.front()) return w2 = "the roof and the floor did not join", nullptr;
        CapResult cap = capPlanarHoles(*j.breps.front(), tol);
        if (!cap.brep || !cap.brep->IsSolid()) return w2 = "its ends could not be closed", nullptr;
        return std::move(cap.brep);
    };
    // Sweep upright (59D2): a tower flaring out of the ground into its walls, swaying and turning, its crown sloped.
    auto sweepUpright = [&](std::string& w2) -> std::unique_ptr<ON_Brep> {
        const double R = spec.round >= 0 ? spec.round * m : 0.3 * side;
        const double flare = std::clamp(spec.swell != 0 ? spec.swell : 0.35, -0.5, 1.0);
        const double topS = 0.85;  // (a sweep's `top` is the far end's height along a low mass, not a tower's taper)
        const ON_2dVector swayDir = towardB >= 0 ? dirOf(towardB) : U;
        const double drift = spec.sway != 0 ? spec.sway * m : 0.12 * side;
        const int ns = std::clamp(spec.sections > 0 ? spec.sections : 9, 4, 12);
        const double crownSlope = std::tan(18 * kPi / 180);
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (int i = 0; i < ns; ++i) {
            const double t = double(i) / (ns - 1);
            Ring r;
            if (!sectionAt(t * H, r)) return w2 = "the mass has no section at " + num(t * H / m) + " m", nullptr;
            const Pt c = urban::centroid(r);
            const double s = (1 + flare * std::pow(1 - t, 4)) * (1 + (topS - 1) * t);
            const ON_2dVector off = swayDir * (drift * std::sin(kPi * t));
            const double a = spec.twist * kPi / 180 * t, ca = std::cos(a), sa = std::sin(a);
            for (Pt& p : r) {
                const ON_2dVector d = (p - c) * s;
                p = c + ON_2dVector(ca * d.x - sa * d.y, sa * d.x + ca * d.y) + off;
            }
            r = roundedRing(r, std::min(R, 0.45 * minSide(r)), eps);
            if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
            const Pt rc = urban::centroid(r);
            // The crown sloped across the sway: its section on a tilted plane under the top.
            const double zb = z0 + t * H - (i == ns - 1 ? crownSlope * 0.5 * side : 0);
            ON_Polyline pl;
            for (const Pt& p : r) pl.Append(ON_3dPoint(p.x, p.y, zb + (i == ns - 1 ? crownSlope * ((p - rc) * swayDir) : 0)));
            pl.Append(pl[0]);
            curves.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        return loftSolid(curves, w2);
    };
    // A folded volume (59D2, cluster): its sides big panels billowing out between corners (folds) that turn as they
    // rise; three levels (foot, middle, top on a slant), each side's panel a surface through them, capped and joined.
    auto foldedVolume = [&](Pt centre, double a, double b, double ang, double h, int corners, double bulge, double turnRad, double flare, double slope,
                            double sink, std::string& w2) -> std::unique_ptr<ON_Brep> {
        const int levels = 3, along = 9;
        const ON_2dVector du(std::cos(ang), std::sin(ang));
        const ON_2dVector ax = U * du.x + V * du.y, ay = perp(ax);
        std::vector<double> jit(static_cast<size_t>(corners));
        for (int k = 0; k < corners; ++k) jit[size_t(k)] = (U01(rng) - 0.5) * 0.5 * kPi / corners;
        // corner k at level L, and side k's points
        auto corner = [&](int k, int L) {
            const double t = double(L) / (levels - 1);
            const double th = 2 * kPi * k / corners + jit[size_t(k)] + 0.25 * kPi + turnRad * t;
            const double sc = 1 + flare * t * (0.6 + 0.4 * t);
            return centre + ax * (a * sc * std::cos(th)) + ay * (b * sc * std::sin(th));
        };
        auto zAt = [&](const Pt& p, int L) {
            const double t = double(L) / (levels - 1);
            return z0 - (1 - t) * sink + h * t + slope * t * ((p - centre) * ax);
        };
        std::vector<std::vector<std::vector<ON_3dPoint>>> sides(static_cast<size_t>(corners), std::vector<std::vector<ON_3dPoint>>(static_cast<size_t>(levels)));
        for (int L = 0; L < levels; ++L)
            for (int k = 0; k < corners; ++k) {
                const Pt A = corner(k, L), B = corner((k + 1) % corners, L);
                const ON_2dVector ab = B - A;
                const ON_2dVector out(ab.y, -ab.x);  // anticlockwise corners: outward to the right
                // Each panel billows its own way: more at mid height, a few in, most out.
                const double sgnb = (k * 7 + 3) % 5 == 0 ? -0.5 : 1;
                const double bl = bulge * sgnb * (L == 1 ? 1.35 : L == 0 ? 0.6 : 1.0);
                for (int j = 0; j < along; ++j) {
                    const double tau = double(j) / (along - 1);
                    const Pt p = j == 0 ? A : j == along - 1 ? B : A + ab * tau + out * (bl * std::sin(kPi * tau));
                    sides[size_t(k)][size_t(L)].push_back(ON_3dPoint(p.x, p.y, zAt(p, L)));
                }
            }
        std::vector<std::unique_ptr<ON_Brep>> faces;
        for (auto& g : sides) {
            auto s = flow::surfaceThroughGrid(g);
            if (!s) return w2 = "a panel could not be fitted", nullptr;
            auto fb = std::make_unique<ON_Brep>();
            ON_Surface* raw = s.release();
            if (!fb->Create(raw)) return delete raw, w2 = "a panel is not a surface", nullptr;
            faces.push_back(std::move(fb));
        }
        std::vector<const ON_Brep*> ptrs;
        for (const auto& f : faces) ptrs.push_back(f.get());
        JoinBrepsResult j = joinBreps(ptrs, tol);
        if (j.breps.size() != 1 || !j.breps.front()) return w2 = "its panels did not join", nullptr;
        CapResult cap = capPlanarHoles(*j.breps.front(), tol);
        if (!cap.brep || !cap.brep->IsSolid()) return w2 = "its foot and top could not be closed", nullptr;
        return std::move(cap.brep);
    };
    std::vector<Piece> made;
    std::string w;
    if (kind == "flow" || kind == "ruled") {
        const bool ruled = kind == "ruled";
        const double R = spec.round >= 0 ? spec.round * m : 0.22 * side;
        if (!ruled && spec.ends > 0 && spec.ends < 1) endsShare = spec.ends;
        const int nSections = spec.sections > 0 ? spec.sections : endsShare > 0 ? 9 : 5;  // an arch wants more sections
        auto b = ruled ? flowSolid(2, R, 0, 0, 0, spec.top >= 0 ? spec.top : 0.7, spec.twist != 0 ? spec.twist : 35, w)
                       : flowSolid(nSections, R, spec.swell, spec.sway, spec.waves, spec.top >= 0 ? spec.top : 1, spec.twist, w);
        if (!b) return why = "massing.form " + kind + ": " + w, false;
        made.push_back(massPiece(std::move(b)));
        F.notes.push_back(kind == "flow" ? "form flow: " + std::to_string(std::clamp(nSections, 2, 12)) + " sections of the mass rounded (" + num(R / m) +
                                               " m) and skinned into one smooth face" +
                                               (endsShare > 0 ? "; low at both ends (" + num(endsShare * 100) + " % of the crest), high in the middle" : std::string())
                                         : "form ruled: the foot and a turned top joined by straight lines");
    } else if (kind == "blob") {
        const int nb = std::clamp(spec.blocks > 0 ? spec.blocks : 3, 1, 8);
        const double soft = spec.softness >= 0 ? spec.softness : 0.5;
        auto b = blobSolid(nb, soft, w);
        if (!b) return why = "massing.form blob: " + w, false;
        made.push_back(massPiece(std::move(b)));
        F.notes.push_back("form blob: " + std::to_string(nb) + " blocks made one soft mass (softness " + num(soft) + ")");
    } else if (kind == "sweep") {
        // Card 59D2: the building is one swept volume whose ground, walls and roof are one surface. Low and middling
        // masses: sections across the plan's length, each a rounded arch standing on the ground, rising from a thin lip
        // at one end (the ground lifting into the roof) to the crest and easing down to the far end, its crest drifting
        // sideways and leaning; the start flared wide. Tall masses: the same idea upright, a skirt flaring into the
        // ground, sections swaying and turning up to a sloped crown.
        auto b = H > 1.4 * 2 * box.hu ? sweepUpright(w) : sweepAlong(w);
        if (!b) return why = "massing.form sweep: " + w, false;
        made.push_back(massPiece(std::move(b)));
        F.notes.push_back(H > 1.4 * 2 * box.hu ? "form sweep: one smooth volume flaring out of the ground, swaying and turning up to a sloped crown"
                                               : "form sweep: one smooth volume whose ground, walls and roof are one surface, rising out of the ground at one end");
    } else if (kind == "peak") {
        // Card 59D2: a mountain: sections narrowing to a small top along a concave line (wide foot, steep summit), the top
        // drifting to one side and turning; its storeys read as strata.
        const double R = spec.round >= 0 ? spec.round * m : 0.3 * side;
        const double topS = std::clamp(spec.top >= 0 ? spec.top : 0.22, 0.05, 1.0);
        const int nsec = std::clamp(spec.sections > 0 ? spec.sections : 8, 3, 12);
        const ON_2dVector swayDir = towardB >= 0 ? dirOf(towardB) : U;
        const double drift = (spec.sway != 0 ? spec.sway * m : 0.18 * side);
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (int i = 0; i < nsec; ++i) {
            const double t = double(i) / (nsec - 1);
            Ring r;
            if (!sectionAt(t * H, r)) return why = "massing.form peak: the mass has no section at " + num(t * H / m) + " m", false;
            const Pt c = urban::centroid(r);
            const double s = topS + (1 - topS) * std::pow(1 - t, 1.7);
            const ON_2dVector off = swayDir * (drift * std::pow(t, 1.5));
            const double a = spec.twist * kPi / 180 * t, ca = std::cos(a), sa = std::sin(a);
            for (Pt& p : r) {
                const ON_2dVector d = (p - c) * s;
                p = c + ON_2dVector(ca * d.x - sa * d.y, sa * d.x + ca * d.y) + off;
            }
            r = roundedRing(r, std::min(R * std::max(s, 0.4), 0.45 * minSide(r)), eps);
            if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
            auto cv = ringCurve(r, z0 + t * H);
            if (!cv) return why = "massing.form peak: a section is too small", false;
            curves.push_back(std::move(cv));
        }
        std::vector<const ON_Curve*> cs;
        for (const auto& c : curves) cs.push_back(c.get());
        flow::FlowLoftOptions fo;
        fo.keepOrder = true;
        fo.cap = true;
        flow::FlowLoftResult fr = flow::flowLoft(cs, fo, tol);
        if (!fr.brep || !fr.capped || !fr.brep->IsSolid()) return why = "massing.form peak: " + (fr.error.empty() ? std::string("it did not close into a solid") : fr.error), false;
        if (fr.quality.selfIntersects) return why = "massing.form peak: it crosses itself: " + fr.quality.text(), false;
        made.push_back(massPiece(std::move(fr.brep)));
        F.notes.push_back("form peak: " + std::to_string(nsec) + " sections narrowing to " + num(topS) + " of the foot along a concave line, the top drifting " +
                          num(drift / m) + " m: a mountain whose storeys read as strata");
    } else if (kind == "cluster") {
        // Card 59D2: a cluster of a few volumes leaning on one another, each skinned in a few large panels: its sides
        // billow out between folds that run up it and turn, its top cut on a slant; the volumes made one solid.
        const int nb = std::clamp(spec.blocks > 0 ? spec.blocks : 4, 1, 8);
        const double var = std::clamp(spec.variation >= 0 ? spec.variation : 0.6, 0.0, 1.0);
        const double billow = std::clamp(spec.billow >= 0 ? spec.billow : 0.5, 0.0, 1.0);
        const double turn = spec.twist != 0 ? spec.twist : 20;
        std::vector<std::unique_ptr<ON_Brep>> vols;
        std::string w2;
        for (int i = 0; i < nb; ++i) {
            const double cx = -box.hu + (i + 0.5) * 2 * box.hu / nb + (U01(rng) - 0.5) * 0.3 * box.hu / nb;
            const double cy = (U01(rng) - 0.5) * 0.5 * box.hv * var;
            const double a = std::clamp(box.hu / nb * (1.25 + 0.4 * U01(rng)), 0.0, box.hu), bb = box.hv * (0.62 + 0.3 * U01(rng));
            const double h = i == nb / 2 ? H : H * (1 - var * (0.25 + 0.3 * U01(rng)));
            const int corners = U01(rng) < 0.5 ? 4 : 5;
            const double ang = (U01(rng) - 0.5) * var * 50 * kPi / 180;
            const double way = U01(rng) < 0.5 ? -1 : 1, much = 0.6 + 0.4 * U01(rng);
            const double tw = turn * way * much * kPi / 180;
            const double flare = 0.18 + 0.3 * var * U01(rng);
            const double slope = (U01(rng) - 0.5) * 0.9 * var;
            const double bulge = 0.03 + 0.08 * billow * (0.5 + U01(rng));
            auto v = foldedVolume(box.c + U * cx + V * cy, a, bb, ang, h, corners, bulge, tw, flare, slope, (i + 1) * 0.11 * m, w2);
            if (v) vols.push_back(std::move(v));
        }
        if (vols.empty()) return why = "massing.form cluster: no volume could be made" + (w2.empty() ? std::string() : ": " + w2), false;
        std::vector<const ON_Brep*> ptrs;
        for (const auto& v : vols) ptrs.push_back(v.get());
        std::string uw;
        auto one = unionOnGround(ptrs, uw);
        BooleanResult u;
        u.error = uw;
        int pieces = 0;
        if (!one.empty()) {
            for (auto& b : one) made.push_back(massPiece(std::move(b))), ++pieces;
        } else {
            for (auto& v : vols) made.push_back(massPiece(std::move(v))), ++pieces;
        }
        F.notes.push_back("form cluster: " + std::to_string(vols.size()) + " volumes, each a few large billowing panels between folds, " +
                          (pieces == 1 ? std::string("made one solid") : std::to_string(pieces) + " solids (" + (u.error.empty() ? "not all touching" : "not joined: " + u.error) + ")"));
    } else if (kind == "ribbon") {
        // The centre line along the plan's length: from the ground before one end up into the wall, over as the roof,
        // down the far wall and out along the ground. It starts at the end away from `toward` (the band runs that way).
        const double rise = std::clamp(spec.rise >= 0 ? spec.rise : 1.0, 0.2, 2.0) * H;
        const double hu = box.hu, L = 2 * hu;
        const double sgn = towardB >= 0 && dirOf(towardB) * U < 0 ? -1 : 1;
        const double sx[] = {-hu - 0.9 * rise, -hu - 0.3 * rise, -hu + 0.03 * L, -hu + 0.22 * L, 0.05 * L, hu - 0.18 * L, hu - 0.01 * L, hu + 0.25 * rise, hu + 0.7 * rise};
        const double sz[] = {0.0, 0.05, 0.5, 0.96, 1.0, 0.93, 0.5, 0.08, 0.0};
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < 9; ++i) {
            const Pt p = box.c + U * (sgn * sx[i]);
            pts.push_back(ON_3dPoint(p.x, p.y, z0 + sz[i] * rise));
        }
        std::vector<double> params{0};
        for (size_t i = 1; i < pts.size(); ++i) params.push_back(params.back() + pts[i].DistanceTo(pts[i - 1]));
        for (double& t : params) t /= params.back();
        auto centre = flow::interpolateCubic(pts, params);
        if (!centre) return why = "massing.form ribbon: its centre line could not be made", false;
        flow::RibbonOptions ro;
        ro.width = std::clamp(spec.width >= 0 ? spec.width : 1.0, 0.2, 3.0) * 2 * box.hv;
        ro.endWidth = 0.7 * ro.width;
        ro.thickness = (spec.thickness >= 0 ? spec.thickness : 0.8) * m;
        ro.twist = spec.twist;
        flow::RibbonResult rr = flow::flowRibbon(*centre, ro, tol);
        if (!rr.brep) return why = "massing.form ribbon: " + rr.error, false;
        Piece band = massPiece(std::move(rr.brep), "skin");
        band.cut = false;
        made.push_back(std::move(band));
        auto glass = body(0.72, 0.8, std::max(groundTop, 0.72 * rise), 0.3 * side);
        if (glass) made.push_back(massPiece(std::move(glass), "glass"));
        F.notes.push_back("form ribbon: one band " + num(ro.width / m) + " m wide from the ground into the wall, over the roof and down again (" +
                          num(rr.length / m) + " m long), a glass body under it");
    } else if (kind == "shell") {
        const int k = std::clamp(spec.supports > 0 ? spec.supports : 4, 3, 12);
        std::vector<ON_3dPoint> sup;
        if (k == 4) {
            const double sxs[4] = {-1, 1, 1, -1}, sys[4] = {-1, -1, 1, 1};
            for (int i = 0; i < 4; ++i) {
                const Pt p = box.c + U * (sxs[i] * box.hu) + V * (sys[i] * box.hv);
                sup.push_back(ON_3dPoint(p.x, p.y, z0));
            }
        } else {
            for (int i = 0; i < k; ++i) {
                const double a = 2 * kPi * (i + 0.5) / k;
                const Pt p = box.c + U * (std::cos(a) * box.hu * 1.05) + V * (std::sin(a) * box.hv * 1.05);
                sup.push_back(ON_3dPoint(p.x, p.y, z0));
            }
        }
        flow::ShellRoofOptions so;
        so.height = std::clamp(spec.rise >= 0 ? spec.rise : 1.0, 0.05, 2.0) * H;
        so.edgeRise = std::clamp(spec.edge >= 0 ? spec.edge : 0.3, 0.0, 0.95);
        so.nudge = std::clamp(spec.nudge >= 0 ? spec.nudge : 0.5, 0.0, 1.0);
        so.thickness = (spec.thickness >= 0 ? spec.thickness : 0.35) * m;
        so.metersPerUnit = 1 / m;
        so.checkQuality = false;  // card 75C: the mass does not read it
        flow::ShellRoofResult sr = flow::shellRoof(sup, so, tol);
        if (!sr.brep && so.thickness > 0) {  // a shell that cannot be thickened (a sharp corner): the surface alone
            so.thickness = 0;
            sr = flow::shellRoof(sup, so, tol);
            if (sr.brep) F.notes.push_back("form shell: it could not be thickened; the surface alone");
        }
        if (!sr.brep) return why = "massing.form shell: " + sr.error, false;
        Piece shell = massPiece(std::move(sr.brep), "skin");
        shell.cut = false;
        made.push_back(std::move(shell));
        const double low = so.edgeRise * so.height;
        auto glass = body(k == 4 ? 0.7 : 0.78, k == 4 ? 0.7 : 0.78, std::max(groundTop, std::min(0.9 * low + 0.25 * so.height, 0.75 * so.height)), 0.35 * side);
        if (glass) made.push_back(massPiece(std::move(glass), "glass"));
        F.notes.push_back("form shell: a thin shell on " + std::to_string(k) + " supports rising " + num(so.height / m) + " m, edges arching to " +
                          num(low / m) + " m, a glass body under it");
    } else if (kind == "plate") {
        // A rounded glass body with a thin plate at every floor and over the roof, standing out past the glass.
        const double R = spec.round >= 0 ? spec.round * m : 0.3 * side;
        Ring r = roundedRing(plan.outer, std::min(R, 0.45 * side), eps);
        if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
        const double over = (spec.size > 0 ? spec.size : 1.2) * m, t = (spec.thickness >= 0 ? spec.thickness : 0.3) * m;
        auto glass = body(1, 1, H, R);
        if (!glass) return why = "massing.form plate: the glass body could not be made", false;
        made.push_back(massPiece(std::move(glass), "glass"));
        Ring big0 = offsetRing(r, over), big;  // at most 96 points (its flat faces are meshed by ear clipping)
        for (size_t i = 0, step = std::max<size_t>(1, (big0.size() + 95) / 96); i < big0.size(); i += step) big.push_back(big0[i]);
        int plates = 0;
        for (size_t k = 1; k < F.levels.size(); ++k) {
            auto b = plateOf(big, z0 + F.levels[k] - t, t);
            if (!b) continue;
            Piece p = massPiece(std::move(b), "skin");
            p.cut = false, p.storey = int(k);
            made.push_back(std::move(p));
            ++plates;
        }
        F.notes.push_back("form plate: a rounded glass body (corners " + num(R / m) + " m) with " + std::to_string(plates) + " thin plates " +
                          num(t / m) + " m thick standing " + num(over / m) + " m out");
    } else if (kind == "crumple") {
        const double R = spec.round >= 0 ? spec.round * m : 0.25 * side;
        // The rough form: a flowing mass, or (blocks given) a cluster of soft volumes.
        auto rough = spec.blocks > 0 ? blobSolid(std::clamp(spec.blocks, 1, 8), spec.softness >= 0 ? spec.softness : 0.7, w)
                                     : flowSolid(spec.sections > 0 ? spec.sections : 4, R, spec.swell != 0 ? spec.swell : 0.1, spec.sway, spec.waves,
                                                 spec.top >= 0 ? spec.top : 0.9, spec.twist, w);
        if (!rough) return why = "massing.form crumple: " + w, false;
        // The skin over the walls and the roof (not under the foot).
        ON_SimpleArray<int> keep;
        for (int fi = 0; fi < rough->m_F.Count(); ++fi) {
            const ON_BrepFace& f = rough->m_F[fi];
            ON_3dPoint c;
            ON_3dVector n;
            const ON_Interval du = f.Domain(0), dv = f.Domain(1);
            if (!f.EvNormal(du.Mid(), dv.Mid(), c, n)) continue;
            if (f.m_bRev) n = -n;
            if (n.z < -0.9 && c.z < z0 + 0.05 * H) continue;
            keep.Append(fi);
        }
        std::unique_ptr<ON_Brep> skin(rough->DuplicateFaces(keep.Count(), keep.Array(), false));
        if (!skin) return why = "massing.form crumple: the skin could not be taken off the form", false;
        flow::CrumpleOptions co;
        co.amount = std::clamp(spec.amount >= 0 ? spec.amount : 0.8, 0.0, 1.0);
        co.fold = std::clamp(spec.fold >= 0 ? spec.fold : 0.6, 0.0, 1.0);
        co.billow = std::clamp(spec.billow >= 0 ? spec.billow : 0.5, 0.0, 1.0);
        co.size = spec.panel > 0 ? spec.panel * m : skin->BoundingBox().Diagonal().Length() / 14;
        co.seed = spec.seed;
        co.bendLimit = 0.03;  // metal sheets at a building's size bend cold further than glass (52D's 1.2 % is for glass)
        flow::CrumpleResult cr = flow::crumple(*skin, co, tol);
        if (!cr.error.empty() && cr.panels.empty()) return why = "massing.form crumple: " + cr.error, false;
        Piece form = massPiece(std::move(rough));
        form.shown = false;
        made.push_back(std::move(form));
        for (auto& pn : cr.panels) {
            Piece p = massPiece(std::move(pn.brep), "panel");
            p.cut = false;
            p.label = flow::panelKindKey(pn.kind);
            made.push_back(std::move(p));
        }
        F.notes.push_back("form crumple: " + std::to_string(cr.panels.size()) + " panels (" + std::to_string(cr.flat) + " flat, " + std::to_string(cr.bendable) +
                          " cold bent, " + std::to_string(cr.fold) + " folded) over a flowing form, folds up to " + num(cr.maxFold) + "°");
    } else if (kind == "shards") {
        const int count = std::clamp(spec.count > 0 ? spec.count : 5, 1, 24);
        const double tiltMax = std::clamp(spec.angle >= 0 ? spec.angle : 16.0, 0.0, 50.0) * kPi / 180;
        const double over = std::clamp(spec.overshoot >= 0 ? spec.overshoot : 0.25, 0.0, 1.0);
        const double var = std::clamp(spec.variation >= 0 ? spec.variation : 0.6, 0.0, 1.0);
        for (int i = 0; i < count; ++i) {
            const double a = (2 * U01(rng) - 1) * var * 30 * kPi / 180;
            const ON_2dVector d = U * std::cos(a) + V * std::sin(a), nrm = perp(d);
            const double wdt = (0.16 + 0.2 * U01(rng)) * 2 * box.hv;
            const double len = 2 * box.hu * (0.7 + 0.45 * U01(rng)) * (1 + over);
            // One random number a line (or a variable): which part of a sum is worked out first differs between systems, and
            // the blades of one seed made another building on Linux.
            const double midV = (2 * U01(rng) - 1) * 0.6 * box.hv, midU = (2 * U01(rng) - 1) * 0.3 * box.hu;
            const Pt mid = box.c + V * midV + U * midU;
            // Acute ends: each end cut on a slant, so a blade ends in a point on one side.
            double k0 = std::tan((25 + 35 * U01(rng)) * kPi / 180), k1 = std::tan((25 + 35 * U01(rng)) * kPi / 180);
            if ((k0 + k1) * wdt > 0.8 * len) {
                const double f = 0.8 * len / ((k0 + k1) * wdt);
                k0 *= f, k1 *= f;
            }
            const Pt a0 = mid - d * (len / 2) - nrm * (wdt / 2), a1 = mid + d * (len / 2) - nrm * (wdt / 2);
            const Pt q[4] = {a0, a1 + d * 0.0, a1 - d * (wdt * k1), a0 + d * (wdt * k0)};
            Pt pq[4] = {q[0], q[1], q[2] + nrm * wdt, q[3] + nrm * wdt};
            if (urban::signedArea(Ring(pq, pq + 4)) < 0) std::swap(pq[1], pq[3]);
            const double h = i == 0 ? H : H * (1 - var * 0.55 * U01(rng));
            // Card 59D2: lifted blades each at their own height (two feet in one plane kept the union from closing).
            const double lift = i > 0 && U01(rng) < 0.3 * var ? (0.3 + 0.025 * i) * H : 0;
            const double lean = 0.4 + 0.6 * U01(rng), leanWay = U01(rng) < 0.5 ? -1 : 1;
            const double tilt = tiltMax * lean * leanWay;
            const double slope = (2 * U01(rng) - 1) * 0.35 * var * h / len;  // the top tilts along the blade
            ON_3dPoint P[8];
            for (int t = 0; t < 4; ++t) {
                const double along = (pq[t] - mid) * d;
                const double foot = lift > 0 ? lift : -(i + 1) * 0.07 * m;
                P[t] = ON_3dPoint(pq[t].x, pq[t].y, z0 + foot);
                // Card 59D2: the lean a shear (each top corner moved by its own height), so every face stays flat. Card
                // 77S: its height above its own foot, sunk below the ground: from the ground the sides were warped by a
                // few millimetres, and the union of the blades came out open, otherwise in metres than in millimetres.
                const double zt = std::max(lift + typical, h + slope * along);
                const Pt top = pq[t] + nrm * (std::tan(tilt) * (zt - foot));
                P[t + 4] = ON_3dPoint(top.x, top.y, z0 + zt);
            }
            auto b = boxOf(P);
            if (b) made.push_back(massPiece(std::move(b)));
        }
        if (made.empty()) return why = "massing.form shards: no blade could be made", false;
        const size_t blades = made.size();
        // Card 59D2 (the user: "overlapping lines, clashing tips"): the blades made one solid, so where they cross is
        // one clean crease and no blade's edge runs on inside another.
        if (made.size() > 1) {
            std::vector<const ON_Brep*> ptrs;
            for (const auto& p : made) ptrs.push_back(p.brep.get());
            std::string uw;
            auto u = unionOnGround(ptrs, uw);
            // A blade our Boolean cannot join (two long blades crossing at a grazing angle) is left out rather than
            // left crossing: blades taken in turn, each kept if the union with those kept still closes.
            size_t dropped = 0;
            if (u.empty()) {
                std::vector<const ON_Brep*> kept{ptrs[0]};
                for (size_t k = 1; k < ptrs.size(); ++k) {
                    auto trial = kept;
                    trial.push_back(ptrs[k]);
                    std::string tw;
                    auto t = unionOnGround(trial, tw);
                    if (!t.empty()) kept = trial, u = std::move(t);
                    else ++dropped;
                }
                if (kept.size() < 2) u.clear();
                if (!u.empty()) F.notes.push_back("form shards: " + std::to_string(dropped) + " blade(s) left out (they could not be joined to the others)");
            }
            if (!u.empty()) {
                std::vector<Piece> one;
                for (auto& b : u) one.push_back(massPiece(std::move(b)));
                made = std::move(one);
            } else {
                F.notes.push_back("form shards: the blades could not be made one solid (" + uw + "); left crossing");
            }
        }
        F.unionPlans = true;
        F.notes.push_back("form shards: " + std::to_string(blades) + " blades with acute ends, leaning up to " + num(tiltMax * 180 / kPi) +
                          "°, crossing and running past the plan" + (made.size() < blades ? ", made one solid" : ""));
    } else if (kind == "capsules") {
        const int cores = std::clamp(spec.cores > 0 ? spec.cores : int(std::lround(2 * box.hu / (22 * m))), 1, 4);
        const double var = std::clamp(spec.variation >= 0 ? spec.variation : 0.4, 0.0, 1.0);
        const double cl = (spec.size > 0 ? spec.size : 4.0) * m, cw = 2.5 * m;
        const double cs = std::clamp(0.3 * side, 4.4 * m, 8 * m);
        const double turn = (spec.angle >= 0 ? spec.angle : 0) * kPi / 180;
        int caps = 0;
        const int per = std::clamp(spec.count > 0 ? spec.count : 6, 1, 16);
        for (int c = 0; c < cores; ++c) {
            const Pt cc = box.c + U * (cores == 1 ? 0 : box.hu * (-1 + (2.0 * c + 1) / cores) * 0.9);
            ON_3dPoint P[8];
            const Pt q[4] = {cc - U * (cs / 2) - V * (cs / 2), cc + U * (cs / 2) - V * (cs / 2), cc + U * (cs / 2) + V * (cs / 2), cc - U * (cs / 2) + V * (cs / 2)};
            const double coreTop = z0 + H + typical;
            for (int t = 0; t < 4; ++t) P[t] = ON_3dPoint(q[t].x, q[t].y, z0), P[t + 4] = ON_3dPoint(q[t].x, q[t].y, coreTop);
            if (auto b = boxOf(P)) made.push_back(massPiece(std::move(b)));
            // Slots round the core: two a face, the capsule standing out from it.
            const ON_2dVector outs[4] = {V, U, -V, -U};
            const int nst = std::max(1, F.storeys > 0 ? F.storeys : int(std::lround(H / typical)));
            const double hc = std::min(0.86 * typical, 2.6 * m);
            for (int st = 1; st < nst; ++st) {
                const double zb = z0 + (F.levels.size() > size_t(st) ? F.levels[size_t(st)] : st * typical);
                std::vector<int> slots(8);
                for (int s = 0; s < 8; ++s) slots[size_t(s)] = s;
                dn::sameShuffle(slots.begin(), slots.end(), rng);
                for (int s2 = 0; s2 < std::min(per, 8); ++s2) {
                    const int s = slots[size_t(s2)];
                    if (U01(rng) < 0.25 * var) continue;
                    const ON_2dVector out = outs[s / 2], along = perp(out);
                    const double off = (s % 2 ? 1 : -1) * cs * 0.25;
                    // A capsule's long side outward; turned a little about its own middle when asked (or at random).
                    const double th = turn + (var > 0 ? (U01(rng) - 0.5) * var * 0.4 : 0);
                    const ON_2dVector o2 = out * std::cos(th) + along * std::sin(th), a2 = perp(o2);
                    const Pt foot = cc + out * (cs / 2) + along * off;
                    const Pt r[4] = {foot - a2 * (cw / 2), foot - a2 * (cw / 2) + o2 * cl, foot + a2 * (cw / 2) + o2 * cl, foot + a2 * (cw / 2)};
                    Pt rr[4] = {r[0], r[1], r[2], r[3]};
                    if (urban::signedArea(Ring(rr, rr + 4)) < 0) std::swap(rr[1], rr[3]);
                    ON_3dPoint C[8];
                    for (int t = 0; t < 4; ++t) C[t] = ON_3dPoint(rr[t].x, rr[t].y, zb + 0.1 * m), C[t + 4] = ON_3dPoint(rr[t].x, rr[t].y, zb + 0.1 * m + hc);
                    auto b = boxOf(C);
                    if (!b) continue;
                    Piece p = massPiece(std::move(b), "capsule");
                    p.cut = false, p.storey = st;
                    made.push_back(std::move(p));
                    ++caps;
                    // Its round window on the outer end.
                    const Pt e = foot + o2 * cl;
                    ON_Plane wp(ON_3dPoint(e.x, e.y, zb + 0.1 * m + hc / 2), ON_3dVector(o2.x, o2.y, 0));
                    ON_Cylinder cyl(ON_Circle(wp, 0.32 * hc), 0.06 * m);
                    std::unique_ptr<ON_Brep> win(ON_BrepCylinder(cyl, true, true));
                    if (win && win->IsValid()) {
                        Piece wpc = massPiece(std::move(win), "window");
                        wpc.cut = false;
                        made.push_back(std::move(wpc));
                    }
                }
            }
        }
        F.notes.push_back("form capsules: " + std::to_string(cores) + " core(s) with " + std::to_string(caps) + " capsules plugged on, each with a round window");
    }
    if (made.empty()) return why = "massing.form " + kind + ": nothing was made", false;
    // Ribbon, shell, capsules keep nothing of the ops' mass (their glass body or cores stand for it).
    F.pieces = std::move(made);
    ON_BoundingBox all;
    F.faces = 0;
    for (const Piece& p : F.pieces) {
        if (!p.brep) continue;
        F.faces += p.brep->m_F.Count();
        all.Union(p.brep->BoundingBox());
    }
    if (all.IsValid()) F.height = all.m_max.z - z0;
    return true;
}

}  // namespace dn::arch::mass

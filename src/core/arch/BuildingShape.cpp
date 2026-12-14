// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65F: Building Rules' own moves (BuildingShape.h). Our own rules of thumb, written from how buildings are commonly
// drawn (an entrance marked by a canopy or a recess, a base set in under the body, a top that steps back or reaches out,
// split levels, an atrium, a roof edge finished with a coping, an eave or a gutter, outbuildings round a court); no code
// from any tool, no building's plan or dimensions.
#include "core/arch/BuildingShape.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

#include "core/arch/MassOps.h"

namespace dn::arch::building::shape {

namespace urban = dn::urban;

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::vector<std::string> wordsOf(const std::string& text)
{
    std::string t = lower(text);
    for (char& c : t)
        if (c == ',' || c == ';' || c == '+' || c == '/') c = ' ';
    std::istringstream is(t);
    std::vector<std::string> out;
    std::string w;
    while (is >> w) out.push_back(w);
    return out;
}

bool has(const std::string& text, const char* word)
{
    for (const std::string& w : wordsOf(text))
        if (w == word) return true;
    return false;
}

bool oneOf(const std::string& w, const std::vector<std::string>& list)
{
    const std::string l = lower(w);
    return l.empty() || std::find(list.begin(), list.end(), l) != list.end();
}

std::string listed(const std::vector<std::string>& list)
{
    std::string s;
    for (size_t i = 0; i < list.size(); ++i) s += (i ? (i + 1 == list.size() ? " or " : ", ") : "") + list[i];
    return s;
}

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
// A count rounded from a ratio of lengths, the same in any unit (a ratio of 5.5 can be 5.4999999999999991 in metres
// and exactly 5.5 in millimetres): nudged by a billionth before rounding.
int roundCount(double ratio) { return int(std::lround(ratio + 1e-9)); }
ON_3dPoint P3(const Pt& p, double z) { return ON_3dPoint(p.x, p.y, z); }

// A ring's edges with their unit directions and outward normals (a counterclockwise outer ring: outward on the right).
struct E {
    Pt a, b;
    ON_2dVector u, out;
    double l = 0;
};
std::vector<E> edgesOf(const Ring& r, bool hole = false)
{
    std::vector<E> out;
    for (size_t k = 0; k < r.size(); ++k) {
        E e;
        e.a = r[k], e.b = r[(k + 1) % r.size()];
        const ON_2dVector d = e.b - e.a;
        e.l = len(d);
        if (!(e.l > 0)) {
            out.push_back(e);
            continue;
        }
        e.u = d / e.l;
        e.out = ON_2dVector(e.u.y, -e.u.x);
        if (hole) e.out = ON_2dVector(e.u.y, -e.u.x);  // a clockwise hole: its right is the court, outside the building
        out.push_back(e);
    }
    return out;
}

void addPiece(Building& B, Part part, int storey, const std::string& fn, const std::string& kind, ON_Brep* br)
{
    if (!br || br->m_F.Count() == 0) {
        delete br;
        return;
    }
    Piece p;
    p.part = part;
    p.storey = storey;
    p.function = fn;
    p.kind = kind;
    p.brep.reset(br);
    p.faces = facesByNormals(*p.brep);
    B.pieces.push_back(std::move(p));
}

// Boxes into one brep.
struct Boxes {
    ON_Brep* b = nullptr;
    void add(ON_Brep* x)
    {
        if (!x) return;
        if (!b) b = x;
        else {
            b->Append(*x);
            delete x;
        }
    }
    // A box on segment a-b (plan) from z up h, from `outFrom` out of the line to `outTo` (along the outward normal).
    void along(const Pt& a, const Pt& b2, double z, double h, double outFrom, double outTo, double extend = 0)
    {
        const ON_2dVector d = b2 - a;
        const double l = len(d);
        if (!(l > 0) || !(h > 0) || !(outTo > outFrom)) return;
        const ON_2dVector u = d / l, n(u.y, -u.x);
        const ON_3dVector U(u.x, u.y, 0), N(n.x, n.y, 0), Z(0, 0, h);
        add(boxBrep(P3(a, z) - U * extend + N * outTo, U * (l + 2 * extend), Z, -N * (outTo - outFrom)));
    }
    // An upright square post centred at c.
    void post(const Pt& c, double z, double h, double s, const ON_2dVector& u)
    {
        const ON_2dVector n(u.y, -u.x);
        const ON_3dVector U(u.x, u.y, 0), N(n.x, n.y, 0);
        add(boxBrep(P3(c, z) - U * (s / 2) + N * (s / 2), U * s, ON_3dVector(0, 0, h), -N * s));
    }
    ON_Brep* take()
    {
        ON_Brep* x = b;
        b = nullptr;
        return x;
    }
    ~Boxes() { delete b; }
};

// The region less a counterclockwise ring (its largest part); false when nothing sensible is left.
bool cutOut(const Region& g, const Ring& cut, double eps, Region& out)
{
    std::vector<urban::Seg> segs;
    urban::addSegments(g, segs);
    urban::addSegments(cut, segs);
    const auto parts = urban::regionWhere(segs, eps, [&](const Pt& p) { return g.contains(p) && !urban::inRing(cut, p); });
    double best = 0;
    for (const Region& r : parts)
        if (r.area() > best) best = r.area(), out = r;
    return best > 0.5 * g.area();
}

// The edge of the ring lying on the line through p along u (within tol) and overlapping [s0, s1] along it.
int edgeOnLine(const Ring& r, const Pt& p, const ON_2dVector& u, double s0, double s1, double tol)
{
    const ON_2dVector n(-u.y, u.x);
    int best = -1;
    double bestLen = 0;
    for (size_t k = 0; k < r.size(); ++k) {
        const Pt& a = r[k];
        const Pt& b = r[(k + 1) % r.size()];
        if (std::fabs((a - p) * n) > tol || std::fabs((b - p) * n) > tol) continue;
        double t0 = (a - p) * u, t1 = (b - p) * u;
        if (t0 > t1) std::swap(t0, t1);
        const double ov = std::min(t1, s1) - std::max(t0, s0);
        if (ov > bestLen) bestLen = ov, best = int(k);
    }
    return best;
}

}  // namespace

const std::vector<std::string>& entryWords()
{
    static const std::vector<std::string> v = {"canopy", "recess", "double"};
    return v;
}
const std::vector<std::string>& groundWords()
{
    static const std::vector<std::string> v = {"none", "pilotis", "recess", "arcade"};
    return v;
}
const std::vector<std::string>& topWords()
{
    static const std::vector<std::string> v = {"none", "setback", "overhang", "crown"};
    return v;
}
const std::vector<std::string>& sectionWords()
{
    static const std::vector<std::string> v = {"none", "split", "atrium"};
    return v;
}
const std::vector<std::string>& edgeWords()
{
    static const std::vector<std::string> v = {"auto", "coping", "eave", "gutter", "flush"};
    return v;
}
const std::vector<std::string>& groupWords()
{
    static const std::vector<std::string> v = {"none", "lot", "all"};
    return v;
}
const std::vector<std::string>& linkWords()
{
    static const std::vector<std::string> v = {"none", "covered", "bridge"};
    return v;
}
const std::vector<std::string>& enclosureWords()
{
    static const std::vector<std::string> v = {"none", "wall"};
    return v;
}

bool any(const Rules& r)
{
    auto on = [](const std::string& w, const char* off) { return !w.empty() && lower(w) != off; };
    return on(r.entry.kind, "none") || on(r.ends.ground, "none") || on(r.ends.top, "none") || on(r.section.kind, "none") || on(r.edge.kind, "auto");
}

std::string check(const Rules& r)
{
    for (const std::string& w : wordsOf(r.entry.kind))
        if (w != "none" && !oneOf(w, entryWords())) return "Entry must be none, or " + listed(entryWords()) + " (not \"" + w + "\")";
    if (!oneOf(r.ends.ground, groundWords())) return "Ground must be " + listed(groundWords()) + " (not \"" + r.ends.ground + "\")";
    if (!oneOf(r.ends.top, topWords())) return "Top must be " + listed(topWords()) + " (not \"" + r.ends.top + "\")";
    if (!oneOf(r.section.kind, sectionWords())) return "Section must be " + listed(sectionWords()) + " (not \"" + r.section.kind + "\")";
    if (!oneOf(r.edge.kind, edgeWords())) return "the roof Edge must be " + listed(edgeWords()) + " (not \"" + r.edge.kind + "\")";
    if (!oneOf(r.group.by, groupWords())) return "Group must be " + listed(groupWords()) + " (not \"" + r.group.by + "\")";
    if (!oneOf(r.group.links, linkWords())) return "the group's links must be " + listed(linkWords()) + " (not \"" + r.group.links + "\")";
    if (!oneOf(r.group.enclosure, enclosureWords())) return "the group's enclosure must be " + listed(enclosureWords()) + " (not \"" + r.group.enclosure + "\")";
    for (const double v : {r.entry.width, r.entry.depth, r.entry.reach, r.ends.groundDepth, r.ends.topDepth, r.section.share, r.edge.depth, r.group.wall})
        if (!std::isfinite(v) || v < 0 || v > 40) return "the moves' lengths are 0 (their default) to 40 m";
    return {};
}

Rules prepared(const Rules& in)
{
    Rules r = in;
    const std::string top = lower(r.ends.top), ground = lower(r.ends.ground), edge = lower(r.edge.kind);
    if (top == "setback" && r.setbackAbove == 0) {
        r.setbackAbove = -std::clamp(r.ends.topStoreys, 1, 6);
        r.setbackDepth = r.ends.topDepth > 0 ? r.ends.topDepth : 2.0;
        r.setbackSides = "all";
    }
    if (ground == "pilotis" && std::none_of(r.massing.begin(), r.massing.end(), [](const Rules::MassOp& o) { return o.op == "pilotis"; })) {
        Rules::MassOp o;
        o.op = "pilotis";
        o.storeys = 1;
        o.depth = r.ends.groundDepth > 0 ? r.ends.groundDepth : 2.4;
        r.massing.insert(r.massing.begin(), o);
    }
    const bool flatRoof = lower(r.roof).empty() || lower(r.roof) == "flat";
    if (edge == "eave") {
        const double reach = r.edge.depth > 0 ? r.edge.depth : 1.2;
        if (flatRoof) r.parapet = 0, r.overhang = r.overhang > 0.05 ? r.overhang : reach, r.fascia = std::max(r.fascia, 0.35);  // the style's own overhang wins
        else r.overhang = std::max(r.overhang, reach);
    } else if (edge == "flush") {
        if (flatRoof) r.parapet = 0, r.overhang = 0;
        else r.overhang = 0.05, r.fascia = std::min(r.fascia >= 0 ? r.fascia : 0.2, 0.12);
    } else if (edge == "gutter" && flatRoof) {
        r.parapet = std::min(r.parapet, 0.45);
    } else if (edge == "coping" && flatRoof && r.parapet <= 0.05) {
        r.parapet = 0.9;
    }
    return r;
}

const FacadeHint* Plans::hintOn(const Pt& a, const Pt& b, double tol) const
{
    static FacadeHint glassHint = [] {
        FacadeHint h;
        h.window = "curtain";
        h.front = 1;
        return h;
    }();
    for (const auto& [p, q] : glass) {
        const ON_2dVector d = q - p;
        const double l = len(d);
        if (!(l > 0)) continue;
        const ON_2dVector u = d / l, n(-u.y, u.x);
        if (std::fabs((a - p) * n) > tol || std::fabs((b - p) * n) > tol) continue;
        const double s = ((a + b) * 0.5 - p) * u;
        if (s > -tol && s < l + tol) return &glassHint;
    }
    return nullptr;
}

Plans plans(const Rules& r, std::vector<Storey>& st, double m, double eps, const EdgeScore& score, std::vector<std::string>& warnings)
{
    Plans P;
    const int n = int(st.size());
    P.voids.assign(st.size(), 0);
    if (n == 0) return P;
    const double tidy = std::max(eps, 0.01 * m);
    // ---- the ground storey set in (an arcade's columns stand on the line it had)
    const std::string ground = lower(r.ends.ground);
    if ((ground == "recess" || ground == "arcade") && n >= 2) {
        const double d = (r.ends.groundDepth > 0 ? std::min(r.ends.groundDepth, 8.0) : 2.4) * m;
        Region in;
        if (offsetRegion(st[0].plan, -d, in) && in.outer.size() >= 3 && in.area() > 0.35 * st[0].plan.area()) {
            P.groundOuter = st[0].plan;
            P.arcade = ground == "arcade";
            st[0].plan = in;
            st[0].area = in.area();
        } else {
            warnings.push_back("the ground storey is too small to set in by " + std::to_string(int(std::lround(d / m * 10)) / 10.0).substr(0, 3) + " m");
        }
    }
    // ---- the top storeys reaching out
    if (lower(r.ends.top) == "overhang" && n >= 2) {
        const double d = (r.ends.topDepth > 0 ? std::min(r.ends.topDepth, 8.0) : 2.0) * m;
        const int k = std::clamp(r.ends.topStoreys, 1, n - 1);
        for (int i = n - k; i < n; ++i) {
            Region out;
            if (offsetRegion(st[size_t(i)].plan, d, out) && out.outer.size() >= 3) st[size_t(i)].plan = out, st[size_t(i)].area = out.area();
        }
    }
    // ---- the entrance recessed (and a double-height lobby behind glass)
    const bool recess = has(r.entry.kind, "recess"), dbl = has(r.entry.kind, "double");
    if ((recess || dbl) && score) {
        const Ring& ring = st[0].plan.outer;
        int best = -1;
        double bestScore = -1e299;
        for (size_t k = 0; k < ring.size(); ++k) {
            const double s = score(st[0].plan, k);
            if (s > bestScore) bestScore = s, best = int(k);
        }
        if (best >= 0) {
            const Pt a = ring[size_t(best)], b = ring[(size_t(best) + 1) % ring.size()];
            const ON_2dVector d = b - a;
            const double L = len(d);
            const ON_2dVector u = d / L, in(-u.y, u.x);
            const double w = std::min(r.entry.width > 0 ? r.entry.width * m : std::clamp(L / 3, 4.8 * m, 12 * m), L - 1.2 * m);
            const double dep = (r.entry.depth > 0 ? r.entry.depth : recess ? 2.4 : 0.6) * m;
            // How deep the plan is behind the entrance (a ray in from its middle).
            const urban::Obb ob = urban::orientedBox(ring);
            const double across = 2 * std::min(ob.hu, ob.hv);
            // within a millionth of a metre: a recess just 0.4 of the plan deep (2.4 m in a 6 m plan) fits in metres and
            // millimetres alike (0.4 * 6 is 2.4000000000000004 in metres, 2400 exactly in millimetres)
            const double eps = 1e-6 * m;
            if (w >= 1.8 * m - eps && dep < 0.4 * across + eps) {
                const Pt c = a + d * 0.5;
                const double outBy = 1.0 * m;
                const Ring cut = {c - u * (w / 2) - in * outBy, c + u * (w / 2) - in * outBy, c + u * (w / 2) + in * dep, c - u * (w / 2) + in * dep};
                const int k = dbl && n >= 3 ? 2 : 1;
                bool ok = true;
                for (int i = 0; i < k && ok; ++i) {
                    Region cutPlan;
                    if (!cutOut(st[size_t(i)].plan, cut, tidy, cutPlan)) {
                        ok = i > 0;  // the storey above not cut: the recess is one storey
                        break;
                    }
                    st[size_t(i)].plan = cutPlan, st[size_t(i)].area = cutPlan.area();
                }
                if (ok) {
                    P.spanA = c - u * (w / 2), P.spanB = c + u * (w / 2), P.hasSpan = true;
                    const Pt back = c + in * dep;
                    P.entrance = edgeOnLine(st[0].plan.outer, back, u, -w / 2 + tidy, w / 2 - tidy, 10 * tidy);
                    if (dbl) P.glass.push_back({back - u * (w / 2), back + u * (w / 2)});
                } else {
                    warnings.push_back("the entrance's recess does not fit the ground storey's plan");
                }
            } else {
                warnings.push_back("the plan is too shallow or the facade too short for a recessed entrance");
            }
        }
    }
    // ---- an atrium through the upper storeys, glass over it
    if (lower(r.section.kind) == "atrium") {
        if (n < 3) {
            warnings.push_back("an atrium needs three storeys or more");
        } else {
            const Region& g = st[1].plan;
            const urban::Obb ob = urban::orientedBox(g.outer);
            const double share = r.section.share > 0 ? std::clamp(r.section.share, 0.03, 0.4) : 0.12;
            const double A = g.area() * share, margin = 6.0 * m;
            double aw = std::sqrt(A * std::max(1.0, ob.hu / std::max(ob.hv, 1e-9))), ad = A / std::max(aw, 1e-9);
            aw = std::min(aw, 2 * ob.hu - 2 * margin), ad = std::min(ad, 2 * ob.hv - 2 * margin);
            if (aw < 4 * m || ad < 4 * m) {
                warnings.push_back("the plan is too narrow for an atrium (6 m of floor all round it)");
            } else {
                const ON_2dVector u = ob.u, v(-u.y, u.x);
                const Pt c = ob.c;
                P.atrium = {c - u * (aw / 2) - v * (ad / 2), c + u * (aw / 2) - v * (ad / 2), c + u * (aw / 2) + v * (ad / 2), c - u * (aw / 2) + v * (ad / 2)};
                const int last = r.section.storeys > 0 ? std::min(n - 1, r.section.storeys) : n - 1;
                Ring hole(P.atrium.rbegin(), P.atrium.rend());
                for (int i = 1; i <= last; ++i) {
                    Region& pl = st[size_t(i)].plan;
                    bool inside = true;
                    for (const Pt& q : P.atrium) inside = inside && pl.contains(q) && urban::distToRing(pl.outer, q) > 2 * m;
                    for (const Ring& h : pl.holes)
                        for (const Pt& q : P.atrium) inside = inside && !urban::inRing(h, q);
                    if (!inside) break;
                    pl.holes.push_back(hole);
                    st[size_t(i)].area = pl.area();
                    P.voids[size_t(i)] = 1;
                    P.atriumToRoof = i == n - 1;
                }
                if (!P.voidAt(1)) P.atrium.clear(), warnings.push_back("no room for an atrium in the upper storeys");
            }
        }
    }
    return P;
}

void addParts(Building& B, const Rules& r, const Plans& p, const Context& c)
{
    if (B.storeys.empty()) return;
    const double m = c.m;
    const Storey& s0 = B.storeys.front();
    const int n = int(B.storeys.size());
    const std::string fn = s0.function;
    // ---- the entrance canopy: the slab over the door carried out, deep and thin-edged
    if (has(r.entry.kind, "canopy")) {
        Pt a, b;
        bool ok = false;
        if (p.hasSpan) {
            a = p.spanA, b = p.spanB, ok = true;
        } else if (c.entranceEdge >= 0 && size_t(c.entranceEdge) < s0.plan.outer.size()) {
            const Ring& g = s0.plan.outer;
            const Pt ea = g[size_t(c.entranceEdge)], eb = g[(size_t(c.entranceEdge) + 1) % g.size()];
            const ON_2dVector d = eb - ea;
            const double L = len(d);
            const double w = std::min(r.entry.width > 0 ? r.entry.width * m : std::clamp(L / 3, 4.8 * m, 12 * m), L - 0.6 * m);
            if (w > 1.5 * m) a = ea + d * 0.5 - (d / L) * (w / 2), b = ea + d * 0.5 + (d / L) * (w / 2), ok = true;
        }
        if (ok) {
            const ON_2dVector u = (b - a) / len(b - a);
            // Card 74G: on a large building the canopy reaches further and its edge is thicker (it read as a sheet).
            const double k = std::clamp(c.scale, 1.0, 2.5);
            const double reach = (r.entry.reach > 0 ? std::min(r.entry.reach, 12.0) : std::min(3.0 * k, 6.0)) * m, t = 0.3 * k * m, side = 0.9 * k * m;
            // At the ground storey's head (over a double-height lobby: the storey above's head).
            const int under = has(r.entry.kind, "double") && n >= 3 ? 1 : 0;
            const double ztop = B.storeys[size_t(under)].z + B.storeys[size_t(under)].height + c.slab;
            Boxes bx;
            bx.along(a - u * side, b + u * side, ztop - t, t, 0, reach);
            addPiece(B, Part::Canopy, under, fn, "entrance canopy", bx.take());
        }
    }
    // ---- the arcade: columns on the line the ground storey was set in from
    if (p.arcade && n >= 2 && !p.groundOuter.outer.empty()) {
        Boxes bx;
        const double cs = 0.5 * m, z = s0.z + c.slab, h = B.storeys[1].z - z;
        for (const E& e : edgesOf(p.groundOuter.outer)) {
            if (!(e.l > 2 * cs)) continue;
            const int nb = std::max(1, roundCount(e.l / std::clamp(c.bay, 3.6 * m, 9.0 * m)));
            for (int j = 0; j < nb; ++j) bx.post(e.a + e.u * (j * e.l / nb) - e.out * cs, z, h, cs, e.u);
        }
        addPiece(B, Part::Wall, 0, fn, "column", bx.take());
    }
    // ---- the crown: a screen of close upright fins on the roof's edge under a deep band, the top read apart from the body
    if (lower(r.ends.top) == "crown" && c.flat) {
        const double H = (r.ends.topDepth > 0 ? std::min(r.ends.topDepth, 30.0) : 4.0) * m, z = c.ztop + c.slab;
        // Card 74G: the fins and the band grow with the building; on a low one (four storeys or fewer) the crown is a
        // deep band over broad close fins, so it reads as a solid top and not as a railing.
        const double k = std::clamp(c.scale, 1.0, 2.5);
        const bool low = c.storeys > 0 && c.storeys <= 4;
        const double fin = (low ? 0.5 : 0.22 * k) * m, deep = 0.6 * k * m, band = std::max(0.6 * k * m, (low ? 0.4 : 0.22) * H);
        const double pitch = (low ? 1.1 : 2.0 * k) * m;
        Boxes bx;
        for (const E& e : edgesOf(c.roofPlan.outer)) {
            if (!(e.l > 1.5 * m)) continue;
            const int nb = std::max(2, roundCount(e.l / pitch));
            for (int j = 0; j < nb; ++j) {
                const double t = j * e.l / nb + (j == 0 ? fin / 2 : 0);
                bx.along(e.a + e.u * (t - fin / 2), e.a + e.u * (t + fin / 2), z, H - band, -deep, 0);
            }
            bx.along(e.a, e.b, z + H - band, band, -deep, 0.05 * m, 0.05 * m);
        }
        addPiece(B, Part::Roof, n, B.storeys.back().function, "crown", bx.take());
    }
    // ---- the atrium's glass roof
    if (p.atriumToRoof && p.atrium.size() >= 3) {
        Region g{p.atrium, {}}, grown;
        if (offsetRegion(g, 0.3 * m, grown)) g = grown;
        addPiece(B, Part::Glass, n, B.storeys.back().function, "skylight", slabBrep(g, c.ztop + c.slab + (c.flat ? 0.0 : 0.0), 0.12 * m));
    }
    // ---- the roof's edge
    const std::string edge = lower(r.edge.kind);
    if (c.flat && edge == "coping" && c.parapet > 0) {
        // Card 74G: a deeper, thicker coping on a large building.
        const double k = std::clamp(c.scale, 1.0, 2.5);
        const double o = (r.edge.depth > 0 ? std::min(r.edge.depth, 0.3) : 0.08 * k) * m, t = 0.25 * k * m, z = c.ztop + c.slab + c.parapet;
        Boxes bx;
        auto ring = [&](const Ring& g, bool hole) {
            for (const E& e : edgesOf(g, hole))
                if (e.l > 0) bx.along(e.a, e.b, z, 0.1 * k * m, -t - o, o, o);
        };
        ring(c.roofPlan.outer, false);
        for (const Ring& h : c.roofPlan.holes) ring(h, true);
        addPiece(B, Part::Roof, n, B.storeys.back().function, "coping", bx.take());
    } else if (c.flat && edge == "gutter") {
        const double z = c.ztop + c.slab + std::max(c.parapet, 0.15 * m), g = 0.22 * std::clamp(c.scale, 1.0, 2.5) * m;  // card 74G: grows with the building
        Boxes bx;
        for (const E& e : edgesOf(c.roofPlan.outer))
            if (e.l > 0) bx.along(e.a, e.b, z - g, g, 0, g, g);
        addPiece(B, Part::Roof, n, B.storeys.back().function, "gutter", bx.take());
    } else if (c.flat && edge == "flush") {
        Boxes bx;
        for (const E& e : edgesOf(c.roofPlan.outer))
            if (e.l > 0) bx.along(e.a, e.b, c.ztop - 0.05 * m, c.slab + 0.2 * m, -0.06 * m, 0.04 * m, 0.04 * m);
        addPiece(B, Part::Roof, n, B.storeys.back().function, "trim", bx.take());
    } else if (!c.flat && edge == "gutter" && c.overhang >= 0) {
        // Along the eaves (not the gables): the roof's outline grown by the overhang.
        Region grown;
        if (offsetRegion(Region{c.roofPlan.outer, {}}, std::max(c.overhang, 0.05 * m), grown) && grown.outer.size() == c.roofPlan.outer.size()) {
            const std::set<int> gables(c.gables.begin(), c.gables.end());
            Boxes bx;
            const auto es = edgesOf(grown.outer);
            for (size_t k = 0; k < es.size(); ++k)
                if (!gables.count(int(k)) && es[k].l > 0.5 * m) {
                    const double g = 0.2 * std::clamp(c.scale, 1.0, 2.5) * m;  // card 74G: grows with the building
                    bx.along(es[k].a, es[k].b, c.eaveZ - g - c.fascia * 0.5, g, 0, g, 0.5 * g);
                }
            addPiece(B, Part::Roof, n, B.storeys.back().function, "gutter", bx.take());
        }
    }
}

// ---- split levels

bool wantsSplit(const Rules& r) { return lower(r.section.kind) == "split"; }

namespace {

void absorb(Building& into, Building&& from)
{
    if (!from.ok) return;
    for (Piece& p : from.pieces) into.pieces.push_back(std::move(p));
    for (std::string& w : from.warnings) into.warnings.push_back(std::move(w));
    for (std::string& w : from.notes) into.notes.push_back(std::move(w));
    for (Unit& u : from.units) into.units.push_back(std::move(u));
    into.gfa += from.gfa;
    into.bays += from.bays;
    into.cores += from.cores;
    into.height = std::max(into.height, from.height);
}

}  // namespace

Building buildSplit(const Input& in, const Rules& rIn, double tol)
{
    Rules r = rIn;
    r.section.kind = "none";
    r.shapeReady = true;
    const double m = r.unit > 0 ? r.unit : 1;
    Building none;
    if (!in.masses.empty() || in.planAt) {
        Building B = build(in, r, tol);
        B.notes.push_back("split levels need an upright mass; built in one");
        return B;
    }
    // The cut: across the plan through its middle, parallel to the street (the facing side, else south).
    const ON_2dVector facing = len(in.facing) > 0 ? in.facing / len(in.facing) : ON_2dVector(0, -1);
    const ON_2dVector along(-facing.y, facing.x);
    const Pt c = urban::centroid(in.footprint.outer);
    double lo = 1e300, hi = -1e300;
    for (const Pt& q : in.footprint.outer) lo = std::min(lo, (q - c) * facing), hi = std::max(hi, (q - c) * facing);
    if (hi - lo < 14 * m) {
        Building B = build(in, r, tol);
        B.notes.push_back("the plan is too shallow for split levels (under 14 m deep); built in one");
        return B;
    }
    const double big = 1e4 * m + 10 * (hi - lo);
    std::vector<urban::Seg> segs;
    urban::addSegments(in.footprint, segs);
    segs.push_back({c - along * big, c + along * big});
    const double eps = std::max(tol, 0.001 * m);
    auto half = [&](bool front) {
        Region out;
        double best = 0;
        for (const Region& g : urban::regionWhere(segs, eps, [&](const Pt& p) { return in.footprint.contains(p) && (((p - c) * facing) > 0) == front; }))
            if (g.area() > best) best = g.area(), out = g;
        return out;
    };
    Input front = in, back = in;
    front.footprint = half(true), back.footprint = half(false);
    if (front.footprint.outer.size() < 3 || back.footprint.outer.size() < 3) {
        Building B = build(in, r, tol);
        B.notes.push_back("the plan could not be cut for split levels; built in one");
        return B;
    }
    // The two halves stand against each other on the cut: no windows there.
    Input::EdgeHint party;
    party.a = c - along * big, party.b = c + along * big;
    party.hint.party = true, party.hint.window = "none", party.hint.balcony = 0, party.hint.front = 0;
    front.hints.push_back(party), back.hints.push_back(party);
    Building F = build(front, r, tol);
    if (!F.ok) return F;
    const double halfStorey = 0.5 * (F.storeys.size() > 1 ? F.storeys[1].height : F.storeys[0].height);
    Rules rb = r;
    rb.entry.kind = "none";  // one entrance, on the street half
    back.z0 = in.z0 + halfStorey;
    Building Bk = build(back, rb, tol);
    absorb(F, std::move(Bk));
    F.notes.push_back("split levels: the back half " + std::to_string(int(std::lround(halfStorey / m * 100))) + " cm up");
    (void)none;
    return F;
}

// ---- several masses as one building

Building buildGroup(const std::vector<Input>& masses, const std::vector<std::string>& roles, const Rules& rIn, double tol)
{
    Building out;
    if (masses.empty()) {
        out.why = "no masses in the group";
        return out;
    }
    const double m = rIn.unit > 0 ? rIn.unit : 1;
    auto roleOf = [&](size_t i) { return i < roles.size() ? lower(roles[i]) : std::string(); };
    size_t main = 0;
    {
        double best = -1;
        for (size_t i = 0; i < masses.size(); ++i) {
            if (roleOf(i) == "main") {
                main = i;
                best = 1e300;
                break;
            }
            const double a = masses[i].footprint.area();
            if (a > best) best = a, main = i;
        }
    }
    // The group's middle: the halls face it (a court), the gate faces away.
    Pt mid(0, 0);
    double areaSum = 0;
    for (const Input& in : masses) {
        const double a = in.footprint.area();
        const Pt c = urban::centroid(in.footprint.outer);
        mid = mid + ON_2dVector(c.x, c.y) * a;
        areaSum += a;
    }
    if (areaSum > 0) mid = Pt(mid.x / areaSum, mid.y / areaSum);
    const double f = std::clamp(rIn.group.secondary > 0 ? rIn.group.secondary : 1.0, 0.5, 1.0);
    std::vector<Building> made(masses.size());
    for (size_t i = 0; i < masses.size(); ++i) {
        Input in = masses[i];
        Rules r = rIn;
        r.group = Rules::Group{};
        const Pt c = urban::centroid(in.footprint.outer);
        ON_2dVector toMid = mid - c;
        const bool gate = roleOf(i) == "gate";
        if (len(toMid) > 0.5 * m && masses.size() > 1) in.facing = gate ? -toMid / len(toMid) : toMid / len(toMid);
        if (gate && len(in.facing) > 0) {
            // A gate house faces out: its outer side toward the street (the main mass's own facing, else south).
            const ON_2dVector want = len(masses[main].facing) > 0 ? masses[main].facing / len(masses[main].facing) : ON_2dVector(0, -1);
            in.facing = want;
            r.entry.kind = "recess";
            r.entry.width = 2.4, r.entry.depth = 1.2;
        }
        if (i != main && f < 0.999) {
            // Secondary: lower storeys (one storey: a lower eave), fewer storeys on a taller mass.
            auto lowered = [&](double h, double plain) { return std::max(2.6, (h > 0 ? h : plain) * f); };
            r.groundHeight = lowered(r.groundHeight, 3.6), r.typicalHeight = lowered(r.typicalHeight, 3.0), r.topHeight = lowered(r.topHeight, r.typicalHeight);
            if (in.height > 0) in.height *= f;
            if (in.storeys > 1) in.storeys = std::max(1, int(std::lround(in.storeys * f)));
        }
        made[i] = build(in, r, tol);
    }
    if (!made[main].ok) return std::move(made[main]);
    out = std::move(made[main]);
    for (size_t i = 0; i < made.size(); ++i)
        if (i != main) {
            if (!made[i].ok) out.warnings.push_back("a mass of the group was left out: " + made[i].why);
            absorb(out, std::move(made[i]));
        }
    const std::string fn = out.storeys.empty() ? std::string("residential") : out.storeys.front().function;
    const double z0 = masses[main].z0;
    // ---- links: from each mass to its nearest other one, across facing parallel sides (at the part nearest the middle)
    const std::string links = lower(rIn.group.links);
    if ((links == "covered" || links == "bridge") && masses.size() > 1) {
        std::set<std::pair<size_t, size_t>> done;
        Boxes floors, posts, roofs, glass;
        int count = 0;
        for (size_t i = 0; i < masses.size(); ++i) {
            double bestGap = 1e300;
            size_t bestJ = i;
            Pt pa, pb;
            double bestW = 0;
            for (size_t j = 0; j < masses.size(); ++j) {
                if (j == i) continue;
                for (const E& ea : edgesOf(masses[i].footprint.outer))
                    for (const E& eb : edgesOf(masses[j].footprint.outer)) {
                        if (!(ea.l > 0) || !(eb.l > 0) || ea.out * eb.out > -0.999) continue;
                        const double gap = (eb.a - ea.a) * ea.out;
                        if (gap < 0.2 * m || gap > 30 * m) continue;
                        double t0 = (eb.a - ea.a) * ea.u, t1 = (eb.b - ea.a) * ea.u;
                        if (t0 > t1) std::swap(t0, t1);
                        const double s0 = std::max(0.0, t0), s1 = std::min(ea.l, t1);
                        const double w = std::min(2.4 * m, s1 - s0);
                        if (w < 1.2 * m) continue;
                        if (gap < bestGap - 1e-6 * m) {
                            // the link's middle along the sides: as near the group's middle as the overlap allows
                            const double want = std::clamp((mid - ea.a) * ea.u, s0 + w / 2, s1 - w / 2);
                            // never through another mass of the group
                            const Pt p0 = ea.a + ea.u * want;
                            bool through = false;
                            for (size_t o = 0; o < masses.size() && !through; ++o) {
                                if (o == i || o == j) continue;
                                for (int sIdx = 1; sIdx < 8 && !through; ++sIdx)
                                    for (const double side : {-0.45, 0.0, 0.45})
                                        through = through || masses[o].footprint.contains(p0 + ea.out * (gap * sIdx / 8.0) + ea.u * (side * w));
                            }
                            if (through) continue;
                            bestGap = gap, bestJ = j, bestW = w;
                            pa = ea.a + ea.u * want, pb = pa + ea.out * gap;
                        }
                    }
            }
            if (bestJ == i) continue;
            const auto key = std::make_pair(std::min(i, bestJ), std::max(i, bestJ));
            if (done.count(key)) continue;
            done.insert(key);
            const ON_2dVector d = pb - pa;
            const double l = len(d);
            const ON_2dVector u = d / l, n(-u.y, u.x);
            const Pt a = pa - n * (bestW / 2), b = pa + n * (bestW / 2);  // across the walk
            (void)a, (void)b;
            if (links == "covered") {
                const double h = 2.7 * m;
                // floor, four posts, a thin roof a little wider than the walk
                Boxes one;
                floors.add(boxBrep(P3(pa - n * (bestW / 2), z0), ON_3dVector(u.x, u.y, 0) * l, ON_3dVector(n.x, n.y, 0) * bestW, ON_3dVector(0, 0, 0.15 * m)));
                for (const double s : {0.25, 0.75})
                    for (const double t : {-1.0, 1.0}) {
                        const Pt q = pa + u * (s * l) + n * (t * (bestW / 2 - 0.15 * m));
                        posts.post(q, z0 + 0.15 * m, h - 0.15 * m, 0.2 * m, u);
                    }
                const double o = 0.3 * m;
                roofs.add(boxBrep(P3(pa - n * (bestW / 2 + o), z0 + h), ON_3dVector(u.x, u.y, 0) * l, ON_3dVector(n.x, n.y, 0) * (bestW + 2 * o), ON_3dVector(0, 0, 0.15 * m)));
            } else {
                // a bridge at the first upper floor of the lower of the two
                const Building* lowB = &out;
                (void)lowB;
                const double zf = z0 + (out.storeys.size() > 1 ? out.storeys[1].z - out.storeys[0].z : 4.0 * m);
                const double h = 3.0 * m;
                floors.add(boxBrep(P3(pa - n * (bestW / 2), zf), ON_3dVector(u.x, u.y, 0) * l, ON_3dVector(n.x, n.y, 0) * bestW, ON_3dVector(0, 0, 0.3 * m)));
                roofs.add(boxBrep(P3(pa - n * (bestW / 2), zf + h), ON_3dVector(u.x, u.y, 0) * l, ON_3dVector(n.x, n.y, 0) * bestW, ON_3dVector(0, 0, 0.25 * m)));
                for (const double t : {-1.0, 1.0})
                    glass.add(boxBrep(P3(pa + n * (t * bestW / 2 - (t > 0 ? 0.05 * m : 0.0)), zf + 0.3 * m), ON_3dVector(u.x, u.y, 0) * l, ON_3dVector(n.x, n.y, 0) * (0.05 * m),
                                      ON_3dVector(0, 0, h - 0.3 * m)));
            }
            ++count;
        }
        addPiece(out, Part::Slab, 0, fn, "link", floors.take());
        addPiece(out, Part::Wall, 0, fn, "column", posts.take());
        addPiece(out, Part::Roof, 0, fn, "link", roofs.take());
        addPiece(out, Part::Glass, 1, fn, "bridge", glass.take());
        if (count > 0) out.notes.push_back("the group: " + std::to_string(count) + (links == "covered" ? " covered walk" : " bridge") + (count == 1 ? "" : "s") + " between its masses");
    }
    // ---- the enclosure: a wall on the group's box where no mass stands, a gate in the front side unless a gate house is there
    if (lower(rIn.group.enclosure) == "wall" && masses.size() > 1) {
        // The box: along the main mass's longest side.
        ON_2dVector u(1, 0);
        double longest = 0;
        for (const E& e : edgesOf(masses[main].footprint.outer))
            if (e.l > longest) longest = e.l, u = e.u;
        const ON_2dVector v(-u.y, u.x);
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
        for (const Input& in : masses)
            for (const Pt& q : in.footprint.outer) {
                const double a = q.x * u.x + q.y * u.y, b = q.x * v.x + q.y * v.y;
                u0 = std::min(u0, a), u1 = std::max(u1, a), v0 = std::min(v0, b), v1 = std::max(v1, b);
            }
        auto P = [&](double a, double b) { return Pt(u.x * a + v.x * b, u.y * a + v.y * b); };
        const Ring box = {P(u0, v0), P(u1, v0), P(u1, v1), P(u0, v1)};
        const double H = (rIn.group.wall > 0 ? std::min(rIn.group.wall, 8.0) : 2.4) * m, t = 0.4 * m, tol2 = 0.35 * m;
        const ON_2dVector facing = len(masses[main].facing) > 0 ? masses[main].facing / len(masses[main].facing) : ON_2dVector(0, -1);
        bool gateHouse = false;
        for (size_t i = 0; i < masses.size(); ++i) gateHouse = gateHouse || roleOf(i) == "gate";
        Boxes bx;
        int frontEdge = -1;
        double frontDot = -2;
        const auto es = edgesOf(box);
        for (size_t k = 0; k < es.size(); ++k)
            if (es[k].out * facing > frontDot) frontDot = es[k].out * facing, frontEdge = int(k);
        for (size_t k = 0; k < es.size(); ++k) {
            const E& e = es[k];
            if (!(e.l > 0)) continue;
            // Where masses stand on this side (their edges on the line), the wall stops.
            std::vector<std::pair<double, double>> taken;
            for (const Input& in : masses)
                for (const E& f2 : edgesOf(in.footprint.outer)) {
                    if (!(f2.l > 0) || std::fabs(f2.u * e.u) < 0.99) continue;
                    if (std::fabs((f2.a - e.a) * e.out) > tol2 || std::fabs((f2.b - e.a) * e.out) > tol2) continue;
                    double s0 = (f2.a - e.a) * e.u, s1 = (f2.b - e.a) * e.u;
                    if (s0 > s1) std::swap(s0, s1);
                    taken.push_back({s0 - 0.05 * m, s1 + 0.05 * m});
                }
            if (int(k) == frontEdge && !gateHouse) {
                const double g = std::min(3.6 * m, 0.3 * e.l);
                taken.push_back({e.l / 2 - g / 2, e.l / 2 + g / 2});
            }
            std::sort(taken.begin(), taken.end());
            double at = 0;
            // Card 73D: the wall's top share a lattice screen of square cells (the same material): air and a little
            // light through it, no view in.
            const double scr = std::clamp(rIn.group.screen, 0.0, 0.8), cell = std::clamp(rIn.group.screenCell, 0.08, 1.0) * m;
            const double bar = std::min(0.06 * m, 0.35 * cell), solidH = H * (1 - scr);
            auto wallTo = [&](double to) {
                if (to - at < 0.5 * m) return;
                const Pt a = e.a + e.u * at, b = e.a + e.u * to;
                if (scr <= 0) {
                    bx.along(a, b, z0, H, -t, 0);
                } else {
                    bx.along(a, b, z0, solidH, -t, 0);
                    for (double z = z0 + solidH + cell; z < z0 + H - bar / 2; z += cell) bx.along(a, b, z - bar / 2, bar, -t, 0);
                    const double L = to - at;
                    const int k = std::max(1, int(std::lround(L / cell)));
                    for (int q = 0; q <= k; ++q) {
                        const double s = std::clamp(at + L * q / k - bar / 2, at, to - bar);
                        bx.along(e.a + e.u * s, e.a + e.u * (s + bar), z0 + solidH, H - solidH, -t, 0);
                    }
                }
                bx.along(a, b, z0 + H, 0.12 * m, -t - 0.1 * m, 0.1 * m);  // a cap
            };
            for (const auto& [s0, s1] : taken) {
                wallTo(std::min(s0, e.l));
                at = std::max(at, s1);
            }
            wallTo(e.l);
        }
        addPiece(out, Part::Wall, 0, fn, "enclosure", bx.take());
    }
    out.notes.push_back("one building of " + std::to_string(masses.size()) + " masses (the main one the largest" +
                           (f < 0.999 ? ", the others " + std::to_string(int(std::lround(f * 100))) + " % of its height" : std::string()) + ")");
    return out;
}

}  // namespace dn::arch::building::shape

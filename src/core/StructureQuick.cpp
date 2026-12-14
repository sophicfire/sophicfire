// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52D: quick numbers for a laid-out structure (core/StructureQuick.h). Our own rules of thumb and words.
#include "core/StructureQuick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <unordered_map>

namespace dn::structure {

namespace {

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const json::Value* quickData()
{
    return layoutData().get("quick");
}

double niceMm(double mm)
{
    if (!(mm > 0)) return 0;
    if (mm < 100) return std::max(5.0, std::round(mm / 5) * 5);
    if (mm < 1000) return std::round(mm / 10) * 10;
    return std::round(mm / 50) * 50;
}

const SizeRule* sizeNamed(const System& sys, const MaterialRule* mat, const json::Value* names)
{
    if (!names || !names->isArray()) return nullptr;
    for (const json::Value& n : names->items) {
        if (!n.isString()) continue;
        if (mat)
            for (const SizeRule& r : mat->sizes)
                if (lower(r.member) == lower(n.s)) return &r;
    }
    for (const json::Value& n : names->items) {
        if (!n.isString()) continue;
        for (const MaterialRule& m : sys.materials)
            for (const SizeRule& r : m.sizes)
                if (lower(r.member) == lower(n.s)) return &r;
    }
    return nullptr;
}

bool spacingLike(const std::string& member)
{
    const std::string m = lower(member);
    for (const char* k : {"spacing", "grid", "module", "mesh"})
        if (m.find(k) != std::string::npos) return true;
    return false;
}

const char* ofWord(const std::string& of, bool zh)
{
    if (of == "cantilever") return zh ? "悬挑长度" : "the cantilever";
    if (of == "rise") return zh ? "矢高" : "the rise";
    if (of == "grid") return zh ? "柱距" : "the bay";
    return zh ? "跨度" : "the span";
}

// A size from a 52A rule: the value, its range and the rule said.
QuickSize sizeFrom(const SizeRule& r, const std::string& of, const Features& f, double spacingM, double mpu)
{
    QuickSize s;
    s.name = r.member;
    s.nameZh = r.memberZh;
    if (r.of == "fixed") {
        s.loMm = std::min(r.lo, r.hi), s.hiMm = std::max(r.lo, r.hi);
        s.mm = 0.5 * (r.lo + r.hi);
        s.rule = fmt("%.0f", s.loMm) + "–" + fmt("%.0f mm usual", s.hiMm);
        s.ruleZh = "常用 " + fmt("%.0f", s.loMm) + "～" + fmt("%.0f 毫米", s.hiMm);
        return s;
    }
    const std::string base = of.empty() ? r.of : of;
    double baseM = base == "grid" ? spacingM : base == "cantilever" ? f.cantilever * mpu : base == "rise" ? f.rise * mpu : (f.span > 0 ? f.span : f.size) * mpu;
    const double baseMm = baseM * 1000;
    if (!(baseMm > 0) || !(r.lo > 0) || !(r.hi > 0)) return s;
    const double a = std::max(baseMm / r.lo, r.minMm), b = std::max(baseMm / r.hi, r.minMm);
    s.loMm = std::min(a, b), s.hiMm = std::max(a, b);
    s.mm = std::max(baseMm / sizeDivisor(r, f), r.minMm);
    s.rule = "1/" + fmt("%g", r.lo) + "–1/" + fmt("%g", r.hi) + " of " + ofWord(base, false) + " (" + fmt("%.1f m", baseM) + ")";
    s.ruleZh = std::string(ofWord(base, true)) + "（" + fmt("%.1f 米", baseM) + "）的 1/" + fmt("%g", r.lo) + "～1/" + fmt("%g", r.hi);
    if (r.by == "curvature") {
        s.rule += ", by curvature (rise/span " + fmt("%.2f", f.riseSpan) + ": 1/" + fmt("%.0f", sizeDivisor(r, f)) + ")";
        s.ruleZh += "，按曲率（矢跨比 " + fmt("%.2f", f.riseSpan) + "：1/" + fmt("%.0f", sizeDivisor(r, f)) + "）";
    }
    if (r.minMm > 0 && s.mm <= r.minMm + 1e-9) {
        s.rule += ", at least " + fmt("%.0f mm", r.minMm);
        s.ruleZh += "，至少 " + fmt("%.0f 毫米", r.minMm);
    }
    return s;
}

struct CheckWords {
    const char *label, *labelZh, *unit;
};

CheckWords checkWords(const std::string& id, Grid g)
{
    if (id == "cantilever_ratio") return {"Cantilever ratio", "悬挑比", ""};
    if (id == "cantilever_m") return {"Cantilever", "悬挑长度", "m"};
    if (id == "support_spacing_m") return {"Support spacing", "支座间距", "m"};
    if (id == "span_m") return {"Span", "跨度", "m"};
    if (id == "rise_span") return {"Rise / span", "矢跨比", ""};
    if (id == "member_m") return {"Longest piece", "最长构件段", "m"};
    if (id == "bracket_m") return {"Longest bracket", "最长托架", "m"};
    if (id == "diagonal_deg") return {"Diagonal angle", "斜杆角度", "°"};  // card 77K: a diagrid's diagonals from level
    if (id == "panel_m") {
        switch (g) {
        case Grid::Trusses: return {"Truss spacing", "桁架间距", "m"};
        case Grid::Arches: return {"Arch spacing", "拱间距", "m"};
        case Grid::Ribs:
        case Grid::Slices: return {"Rib spacing", "肋间距", "m"};
        case Grid::Frame: return {"Column bay", "柱跨", "m"};
        case Grid::Diagrid: return {"Module height", "模数高", "m"};
        case Grid::SpaceFrame: return {"Module", "网架模数", "m"};
        default: return {"Grid size", "网格尺寸", "m"};
        }
    }
    return {"", "", ""};
}

std::string valueText(const std::string& id, double v, bool zh)
{
    if (id == "diagonal_deg") return fmt("%.0f°", v);
    if (id == "rise_span") return ratioText(v) + " (" + fmt("%.2f", v) + ")";
    if (id == "cantilever_ratio") return fmt("%.2f", v);
    return fmt(v < 10 ? "%.1f" : "%.0f", v) + (zh ? " 米" : " m");
}

std::string boundText(const std::string& id, double v, bool zh)
{
    if (id == "diagonal_deg") return fmt("%.0f°", v);
    if (id == "rise_span") return ratioText(v);
    if (id == "cantilever_ratio") return fmt("%.2f", v);
    return fmt(v < 10 ? "%.1f" : "%.0f", v) + (zh ? " 米" : " m");
}

std::string overText(const std::string& id, double v, bool zh)
{
    if (id == "diagonal_deg") return fmt("%.0f°", v);
    if (id == "rise_span" || id == "cantilever_ratio") return fmt("%.2f", v);
    return fmt(v < 10 ? "%.1f" : "%.0f", v) + (zh ? " 米" : " m");
}

std::string rangeText(const QuickCheck& c, bool zh)
{
    if (c.lo && c.hi) return (zh ? "常见 " : "common ") + boundText(c.id, *c.lo, zh) + (zh ? "～" : "–") + boundText(c.id, *c.hi, zh);
    if (c.hi) return (zh ? "常见在 " : "common up to ") + boundText(c.id, *c.hi, zh) + (zh ? " 以内" : "");
    if (c.lo) return (zh ? "常见不小于 " : "common from ") + boundText(c.id, *c.lo, zh);
    return {};
}

void sayCheck(QuickCheck& c, const json::Value* advice, const std::string& adviceKey = {})
{
    const std::string v = valueText(c.id, c.value, false), vz = valueText(c.id, c.value, true);
    if (c.ok) {
        c.text = c.label + " " + v + " (" + rangeText(c, false) + ")";
        c.textZh = c.labelZh + " " + vz + "（" + rangeText(c, true) + "）";
        return;
    }
    const double ref = c.over > 0 ? *c.hi : *c.lo;
    const double pct = ref > 0 ? 100 * std::fabs(c.over) / ref : 0;
    c.text = c.label + " " + v + ": " + overText(c.id, std::fabs(c.over), false) + (c.over > 0 ? " over" : " under") + " the common " + boundText(c.id, ref, false) +
             " (" + (c.over > 0 ? "+" : "−") + fmt("%.0f%%", pct) + ")";
    c.textZh = c.labelZh + " " + vz + "：比常见的 " + boundText(c.id, ref, true) + (c.over > 0 ? " 超出 " : " 少 ") + overText(c.id, std::fabs(c.over), true) + "（" +
               fmt("%.0f%%", pct) + "）";
    // Card 77K: a grid's own words first ("panel_m_frame": a column bay, "panel_m_diagrid": a module), then the check's.
    const json::Value* a = advice && !adviceKey.empty() ? advice->get(adviceKey) : nullptr;
    if (!a && advice) a = advice->get(c.id);
    if (a) {
        c.advice = a->str(c.over > 0 ? "high" : "low");
        c.adviceZh = a->str(c.over > 0 ? "high_zh" : "low_zh", c.advice);
    }
}

}  // namespace

const QuickSize* Quick::zone() const
{
    for (const QuickSize& s : sizes)
        if (s.zone && s.mm > 0) return &s;
    return nullptr;
}

std::string depthText(double mm)
{
    mm = niceMm(mm);
    if (mm >= 1000) return fmt(mm >= 10000 ? "%.0f m" : "%.1f m", mm / 1000);
    return fmt("%.0f mm", mm);
}

Quick quick(const LayoutResult& r)
{
    Quick q;
    if (!r.system) return q;
    const System& sys = *r.system;
    const double mpu = r.metersPerUnit > 0 ? r.metersPerUnit : 0.001;
    const Features& f = r.read.f;
    q.system = sys.id;
    q.name = sys.name;
    q.nameZh = sys.nameZh;
    q.material = r.material;
    q.grid = gridKey(r.grid);
    q.gridName = gridName(r.grid);
    q.gridNameZh = gridNameZh(r.grid);
    q.spacingM = r.spacing * mpu;
    q.lengthM = r.totalLength * mpu;
    q.members = int(r.members.size());
    q.nodes = int(r.nodes.size());
    q.shellMm = r.shellThickness * mpu * 1000;
    const MaterialRule* mat = sys.material(r.material);
    const json::Value* defaults = quickData();
    const json::Value& own = sys.quick;

    // ---- what to leave
    std::vector<const SizeRule*> used;
    if (const json::Value* zone = own.get("zone"); zone && zone->isArray())
        for (const json::Value& z : zone->items) {
            const SizeRule* rule = sizeNamed(sys, mat, z.get("sizes"));
            if (!rule) continue;
            used.push_back(rule);
            QuickSize s = sizeFrom(*rule, z.str("of"), f, q.spacingM, mpu);
            if (!(s.mm > 0)) continue;
            s.zone = true;
            s.what = z.str("what");
            s.whatZh = z.str("what_zh", s.what);
            // Drawn smaller (a gridshell member kept to a share of its grid spacing).
            for (const auto& c : r.capped)
                if (std::fabs(c.ruleMm - s.mm) <= 0.02 * s.mm) s.drawnMm = c.usedMm;
            q.sizes.push_back(std::move(s));
        }
    // A cantilever truss added to the system (52C's add-on).
    if (r.roleCount[int(Role::Cantilever)] > 0 && sys.id != "core_megatruss" && sys.id != "suspended" && f.cantilever > 0) {
        const json::Value* c = layoutData().get("cantilever");
        const json::Value* t = c ? c->get("truss") : nullptr;
        const json::Value* d = t ? t->get("depth") : nullptr;
        const json::Value* range = t ? t->get("range") : nullptr;
        const double div = d ? d->num("divisor", 6) : 6;
        QuickSize s;
        s.name = "Cantilever truss depth";
        s.nameZh = "悬挑桁架高";
        s.what = "the cantilever truss's depth at its root";
        s.whatZh = "悬挑桁架根部的高";
        const double L = f.cantilever * mpu * 1000;
        s.mm = L / div;
        const double lo = range && range->isArray() && range->items.size() == 2 ? range->items[0].n : div;
        const double hi = range && range->isArray() && range->items.size() == 2 ? range->items[1].n : div;
        s.loMm = L / hi, s.hiMm = L / lo;
        s.rule = "1/" + fmt("%g", lo) + "–1/" + fmt("%g", hi) + " of the cantilever (" + fmt("%.1f m", L / 1000) + ")";
        s.ruleZh = "悬挑长度（" + fmt("%.1f 米", L / 1000) + "）的 1/" + fmt("%g", lo) + "～1/" + fmt("%g", hi);
        s.zone = true;
        q.sizes.push_back(std::move(s));
    }
    // The material's other sizes (not spacings: those are checked).
    if (mat)
        for (const SizeRule& rule : mat->sizes) {
            if (std::find(used.begin(), used.end(), &rule) != used.end() || spacingLike(rule.member)) continue;
            QuickSize s = sizeFrom(rule, {}, f, q.spacingM, mpu);
            if (s.mm > 0) q.sizes.push_back(std::move(s));
        }
    for (const QuickSize& s : q.sizes)
        if (s.drawnMm > 0) {
            q.notes.push_back("Drawn at " + depthText(s.drawnMm) + " (" + s.name + "): the grid is too fine for " + depthText(s.mm) +
                              " members; a larger grid or a second layer takes them.");
            q.notesZh.push_back("画的是 " + depthText(s.drawnMm) + "（" + s.nameZh + "）：这个网格放不下 " + depthText(s.mm) + " 的杆件；放大网格或者做成双层。");
        }

    // ---- the longest piece between joints
    const double size = std::max(f.size, 1e-9);
    const double cell = std::max(size * 2e-4, 1e-9);
    std::vector<std::string> continuous;
    if (const json::Value* c = own.get("continuous"); c && c->isArray())
        for (const json::Value& v : c->items) continuous.push_back(lower(v.str("")));
    const json::Value* checksOwn = own.get("checks");
    const json::Value* checksDefault = defaults ? defaults->get("checks") : nullptr;
    auto bound = [&](const char* id) -> const json::Value* {
        if (checksOwn)
            if (const json::Value* b = checksOwn->get(id)) return b;
        return nullptr;
    };
    double pieceLimit = 12;
    if (const json::Value* b = bound("member_m")) pieceLimit = b->num("max", 12);
    else if (const json::Value* b2 = checksDefault ? checksDefault->get("member_m") : nullptr) pieceLimit = b2->num("max", 12);
    double longest = 0;
    int longPieces = 0;
    // Each member cut where a node lies on it (within a hair of a segment): the pieces between joints.
    const double near = std::max(cell * 1.5, 0.03 * std::max(r.spacing, cell));
    for (const Member& m : r.members) {
        if (m.role == Role::Support || m.role == Role::Edge || m.section == "line") continue;  // setting-out lines are not pieces
        const std::string what = lower(m.what);
        bool cont = false;
        for (const std::string& k : continuous) cont = cont || what.find(k) != std::string::npos;
        if (cont || m.line.Count() < 2) continue;
        ON_BoundingBox bb = m.line.BoundingBox();
        bb.m_min -= ON_3dVector(near, near, near);
        bb.m_max += ON_3dVector(near, near, near);
        std::vector<double> at;  // distances along the member
        std::vector<double> cum(size_t(m.line.Count()), 0.0);
        for (int i = 1; i < m.line.Count(); ++i) cum[size_t(i)] = cum[size_t(i - 1)] + m.line[i - 1].DistanceTo(m.line[i]);
        for (const ON_3dPoint& p : r.nodes) {
            if (!bb.IsPointIn(p)) continue;
            double best = near, where = -1;
            for (int i = 1; i < m.line.Count(); ++i) {
                const ON_Line seg(m.line[i - 1], m.line[i]);
                double t = 0;
                if (!seg.ClosestPointTo(p, &t)) continue;
                t = std::clamp(t, 0.0, 1.0);
                const double d = seg.PointAt(t).DistanceTo(p);
                if (d < best) best = d, where = cum[size_t(i - 1)] + t * (cum[size_t(i)] - cum[size_t(i - 1)]);
            }
            if (where >= 0) at.push_back(where);
        }
        at.push_back(0);
        at.push_back(cum.back());
        std::sort(at.begin(), at.end());
        for (size_t i = 1; i < at.size(); ++i) {
            const double L = (at[i] - at[i - 1]) * mpu;
            if (L <= 1e-9) continue;
            longest = std::max(longest, L);
            if (L > pieceLimit) ++longPieces;
        }
    }
    q.longestPieceM = longest;
    q.longPieces = longPieces;

    // ---- the checks
    const json::Value* advice = defaults ? defaults->get("advice") : nullptr;
    // Card 77K: each range's basis (the system's own words first, then the defaults'), and a grid's own advice.
    const json::Value* basisOwn = own.get("basis");
    const json::Value* basisDefault = defaults ? defaults->get("basis") : nullptr;
    auto check = [&](const char* id, double value, bool applies) {
        if (!applies) return;
        const json::Value* b = bound(id);
        if (!b && checksDefault) b = checksDefault->get(id);  // member_m, diagonal_deg: the defaults' range
        if (!b || !b->isObject()) return;
        QuickCheck c;
        c.id = id;
        const CheckWords w = checkWords(id, r.grid);
        c.label = w.label, c.labelZh = w.labelZh, c.unit = w.unit;
        c.value = value;
        if (const json::Value* v = b->get("min"); v && v->isNumber()) c.lo = v->n;
        if (const json::Value* v = b->get("max"); v && v->isNumber()) c.hi = v->n;
        if (c.hi && value > *c.hi * (1 + 1e-9)) c.ok = false, c.over = value - *c.hi;
        else if (c.lo && value < *c.lo * (1 - 1e-9)) c.ok = false, c.over = value - *c.lo;
        sayCheck(c, advice, std::string(id) == "panel_m" ? std::string("panel_m_") + gridKey(r.grid) : std::string());
        const json::Value* bs = basisOwn ? basisOwn->get(id) : nullptr;
        if (!bs && basisDefault) bs = basisDefault->get(std::string(id) == "panel_m" ? std::string("panel_m_") + gridKey(r.grid) : std::string(id));
        if (!bs && basisDefault) bs = basisDefault->get(id);
        if (bs) {
            c.basis = bs->str("en");
            c.basisZh = bs->str("zh", c.basis);
        }
        if (!c.ok) ++q.failing;
        q.checks.push_back(std::move(c));
    };
    bool cantilevered = f.cantilever > 0 && f.cantileverRatio > 0;
    // Card 77K: a shell's or gridshell's corners rising free from its supports (a hyperbolic paraboloid on two low
    // corners) are its free edges, carried by the edge members along them, not cantilevers; and with only two support
    // groups their spacing is the span (checked as the span).
    bool shellActing = false;
    for (const char* k : {"hypar_shell", "thin_concrete_shell", "steel_gridshell", "timber_gridshell_bent", "timber_gridshell_rigid", "cable_net_membrane"})
        shellActing = shellActing || sys.id == k;
    bool freeEdge = false;
    if (shellActing && cantilevered && f.cantileverAt.IsValid() && !r.read.supports.empty()) {
        double supZ = 0;
        int n = 0;
        for (const SupportGroup& g : r.read.supports)
            for (const ON_3dPoint& p : g.points) supZ += p.z, ++n;
        supZ = n > 0 ? supZ / n : f.groundZ;
        freeEdge = f.cantileverAt.z - supZ > 0.25 * f.cantilever;
    }
    if (freeEdge) {
        cantilevered = false;
        q.notes.push_back("The corners rising free of the supports (" + fmt("%.1f m", f.cantilever * mpu) +
                          " out) are the shell's free edges: its edge members carry them (sizes above); not checked as a cantilever.");
        q.notesZh.push_back("离开支座升起的角（伸出 " + fmt("%.1f 米", f.cantilever * mpu) + "）是壳的自由边：由边缘构件承担（见上面的尺寸），不按悬挑检查。");
    }
    const bool twoSupports = shellActing && r.read.supports.size() == 2;
    check("cantilever_ratio", f.cantileverRatio, cantilevered);
    check("cantilever_m", f.cantilever * mpu, cantilevered);
    check("support_spacing_m", f.supportSpacing * mpu, f.supportSpacing > 0 && r.read.supports.size() >= 2 && !twoSupports);
    check("span_m", f.span * mpu, f.span > 0);
    check("rise_span", f.riseSpan, f.span > 0 && f.rise > 0);
    check("panel_m", q.spacingM, q.spacingM > 0);
    check("member_m", longest, longest > 0);
    check("bracket_m", r.longestBracket * mpu, r.longestBracket > 0);
    // Card 77K: a diagrid's diagonals, by their mean angle from level (the primary members that are neither level nor
    // upright), length-weighted.
    if (r.grid == Grid::Diagrid) {
        double sum = 0, weight = 0;
        for (const Member& m : r.members) {
            if (m.role != Role::Primary) continue;
            for (int i = 1; i < m.line.Count(); ++i) {
                const ON_3dVector d = m.line[i] - m.line[i - 1];
                const double h = std::hypot(d.x, d.y), L = d.Length();
                if (!(L > 0)) continue;
                const double deg = std::atan2(std::fabs(d.z), h) * 180 / ON_PI;
                if (deg < 10 || deg > 85) continue;
                sum += deg * L, weight += L;
            }
        }
        if (weight > 0) check("diagonal_deg", sum / weight, true);
    }

    // ---- panels
    const json::Value* flat = defaults ? defaults->get("flatness") : nullptr;
    QuickPanels& P = q.panels;
    const Flatness F = flatness();
    P.flatShare = F.flatShare, P.coldBentShare = F.coldBentShare;
    P.kind = own.str("panels", "cladding");
    P.applies = r.panels > 0 && P.kind != "none";
    if (P.applies) {
        P.panels = r.panels;
        double biggest = 0;
        for (const auto& [w, d] : r.panelWarps) {
            const double share = d > 0 ? w / d : 0;
            P.maxWarpShare = std::max(P.maxWarpShare, share);
            biggest = std::max(biggest, double(d) * mpu);
            const int kind = panelKind(w, d, mpu, F);  // card 77K: each panel's own cold-bent limit
            if (kind == 0) ++P.flat;
            else if (kind == 1) ++P.coldBent;
            else ++P.beyond;
        }
        P.coldBentMm = biggest > 0 ? coldBentLimitMm(biggest, F) : F.coldBentMm;
        if (r.panelWarps.empty()) P.flat = r.panels - r.nonPlanar, P.beyond = r.nonPlanar;
        P.maxWarpMm = r.maxWarp * mpu * 1000;
        P.adviceKey = (P.coldBent + P.beyond) == 0 ? "flat" : P.kind == "membrane" ? "membrane" : P.kind == "cladding" ? "cladding" : P.beyond > 0 ? "beyond" : "cold_bent";
        if (const json::Value* fa = defaults ? defaults->get("flat_advice") : nullptr)
            if (const json::Value* a = fa->get(P.adviceKey)) {
                P.advice = a->str("en");
                P.adviceZh = a->str("zh", P.advice);
            }
        if (P.adviceKey == "beyond" && r.grid == Grid::Curvature) {
            P.advice = "panels warp past cold-bent glass even along the curvature lines: triangles there, or a smaller grid";
            P.adviceZh = "沿主曲率线的嵌板也翘得超过冷弯玻璃：那里用三角网格，或者缩小网格";
        }
    }
    return q;
}

// ---------------------------------------------------------------- card 59F: the flatness rule for others

Flatness flatness()
{
    Flatness F;
    const json::Value* defaults = quickData();
    if (const json::Value* flat = defaults ? defaults->get("flatness") : nullptr) {
        F.flatShare = flat->num("flat_share", F.flatShare);
        F.coldBentShare = flat->num("cold_bent_share", F.coldBentShare);
        F.coldBentMm = flat->num("cold_bent_mm", F.coldBentMm);
        F.stressMpa = flat->num("stress_mpa", F.stressMpa);
        F.modulusMpa = flat->num("modulus_mpa", F.modulusMpa);
        F.poisson = flat->num("poisson", F.poisson);
    }
    return F;
}

double coldBentPlyMm(double diagonalM)
{
    return diagonalM < 1.5 ? 6 : diagonalM < 2.5 ? 8 : diagonalM < 3.5 ? 10 : 12;
}

double coldBentLimitMm(double diagonalM, const Flatness& f)
{
    if (!(diagonalM > 0)) return 0;
    const double d = diagonalM * 1000, ab = d * d / 2, t = coldBentPlyMm(diagonalM);
    const double byStress = f.modulusMpa > 0 ? 2 * (1 + f.poisson) * f.stressMpa * ab / (f.modulusMpa * t) : 0;
    return std::min(byStress, f.coldBentShare * d);
}

double panelWarp(const std::vector<ON_3dPoint>& c, double& diag)
{
    // The same measure as StructureLayout's panels: the corners' largest distance from the plane through their middle
    // with the polygon's (Newell) normal.
    diag = 0;
    for (size_t i = 0; i < c.size(); ++i)
        for (size_t j = i + 1; j < c.size(); ++j) diag = std::max(diag, c[i].DistanceTo(c[j]));
    if (c.size() < 4) return 0;
    ON_3dVector n(0, 0, 0);
    ON_3dPoint m(0, 0, 0);
    for (size_t i = 0; i < c.size(); ++i) {
        const ON_3dPoint &a = c[i], &b = c[(i + 1) % c.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
        m += a;
    }
    m /= double(c.size());
    if (!n.Unitize()) return 0;
    double w = 0;
    for (const ON_3dPoint& p : c) w = std::max(w, std::fabs((p - m) * n));
    return w;
}

int panelKind(double warp, double diag, double mpu, const Flatness& f)
{
    const double share = diag > 0 ? warp / diag : 0, mm = warp * mpu * 1000;
    if (share <= f.flatShare) return 0;
    if (mm <= coldBentLimitMm(diag * mpu, f) * (1 + 1e-9)) return 1;  // card 77K: panel by panel
    return 2;
}

void setPanels(Quick& q, int panels, int flat, int coldBent, int beyond, double maxWarpMm, double maxWarpShare)
{
    QuickPanels& P = q.panels;
    const Flatness F = flatness();
    P.flatShare = F.flatShare, P.coldBentShare = F.coldBentShare;
    // Card 77K: the limit said is the largest panel's (from its warp and share, a diagonal of warp / share).
    P.coldBentMm = maxWarpShare > 0 ? coldBentLimitMm(maxWarpMm / 1000 / maxWarpShare, F) : F.coldBentMm;
    P.applies = panels > 0;
    P.kind = "glass";
    P.panels = panels, P.flat = flat, P.coldBent = coldBent, P.beyond = beyond;
    P.maxWarpMm = maxWarpMm, P.maxWarpShare = maxWarpShare;
    P.adviceKey = (coldBent + beyond) == 0 ? "flat" : beyond > 0 ? "beyond" : "cold_bent";
    P.advice.clear(), P.adviceZh.clear();
    const json::Value* defaults = quickData();
    if (const json::Value* fa = defaults ? defaults->get("flat_advice") : nullptr)
        if (const json::Value* a = fa->get(P.adviceKey)) {
            P.advice = a->str("en");
            P.adviceZh = a->str("zh", P.advice);
        }
}

// ---------------------------------------------------------------- JSON

json::Value quickJson(const Quick& q)
{
    using json::Value;
    Value o = Value::object();
    o.set("system", Value::string(q.system));
    o.set("name", Value::string(q.name));
    o.set("name_zh", Value::string(q.nameZh));
    o.set("material", Value::string(q.material));
    o.set("grid", Value::string(q.grid));
    o.set("grid_name", Value::string(q.gridName));
    o.set("grid_name_zh", Value::string(q.gridNameZh));
    o.set("spacing_m", Value::number(std::round(q.spacingM * 1000) / 1000));
    o.set("total_length_m", Value::number(std::round(q.lengthM * 10) / 10));
    o.set("members", Value::number(q.members));
    o.set("nodes", Value::number(q.nodes));
    o.set("longest_piece_m", Value::number(std::round(q.longestPieceM * 100) / 100));
    o.set("long_pieces", Value::number(q.longPieces));
    o.set("shell_mm", Value::number(std::round(q.shellMm)));
    if (const QuickSize* z = q.zone()) {
        o.set("leave_mm", Value::number(niceMm(z->mm)));
        o.set("leave", Value::string(depthText(z->mm)));
    }
    Value sizes = Value::array();
    for (const QuickSize& s : q.sizes) {
        Value x = Value::object();
        x.set("name", Value::string(s.name));
        x.set("name_zh", Value::string(s.nameZh));
        if (!s.what.empty()) x.set("what", Value::string(s.what)), x.set("what_zh", Value::string(s.whatZh));
        x.set("rule", Value::string(s.rule));
        x.set("rule_zh", Value::string(s.ruleZh));
        x.set("mm", Value::number(niceMm(s.mm)));
        x.set("lo_mm", Value::number(niceMm(s.loMm)));
        x.set("hi_mm", Value::number(niceMm(s.hiMm)));
        if (s.drawnMm > 0) x.set("drawn_mm", Value::number(niceMm(s.drawnMm)));
        x.set("zone", Value::boolean(s.zone));
        sizes.push(std::move(x));
    }
    o.set("sizes", std::move(sizes));
    Value checks = Value::array();
    for (const QuickCheck& c : q.checks) {
        Value x = Value::object();
        x.set("id", Value::string(c.id));
        x.set("label", Value::string(c.label));
        x.set("label_zh", Value::string(c.labelZh));
        x.set("unit", Value::string(c.unit));
        x.set("value", Value::number(std::round(c.value * 1000) / 1000));
        if (c.lo) x.set("min", Value::number(*c.lo));
        if (c.hi) x.set("max", Value::number(*c.hi));
        x.set("ok", Value::boolean(c.ok));
        x.set("over", Value::number(std::round(c.over * 1000) / 1000));
        x.set("text", Value::string(c.text));
        x.set("text_zh", Value::string(c.textZh));
        if (!c.advice.empty()) x.set("advice", Value::string(c.advice)), x.set("advice_zh", Value::string(c.adviceZh));
        if (!c.basis.empty()) x.set("basis", Value::string(c.basis)), x.set("basis_zh", Value::string(c.basisZh));  // card 77K
        checks.push(std::move(x));
    }
    o.set("checks", std::move(checks));
    o.set("out_of_range", Value::number(q.failing));
    if (q.panels.applies) {
        const QuickPanels& P = q.panels;
        Value p = Value::object();
        p.set("kind", Value::string(P.kind));
        p.set("panels", Value::number(P.panels));
        p.set("flat", Value::number(P.flat));
        p.set("cold_bent", Value::number(P.coldBent));
        p.set("beyond", Value::number(P.beyond));
        p.set("max_warp_mm", Value::number(std::round(P.maxWarpMm)));
        p.set("max_warp_pct", Value::number(std::round(P.maxWarpShare * 1000) / 10));
        p.set("flat_pct", Value::number(P.flatShare * 100));
        p.set("cold_bent_pct", Value::number(P.coldBentShare * 100));
        p.set("cold_bent_mm", Value::number(P.coldBentMm));
        p.set("advice_key", Value::string(P.adviceKey));
        p.set("advice", Value::string(P.advice));
        p.set("advice_zh", Value::string(P.adviceZh));
        o.set("panels", std::move(p));
    }
    Value notes = Value::array(), notesZh = Value::array();
    for (const auto& n : q.notes) notes.push(Value::string(n));
    for (const auto& n : q.notesZh) notesZh.push(Value::string(n));
    o.set("notes", std::move(notes));
    o.set("notes_zh", std::move(notesZh));
    o.set("concept", Value::string("Empirical ranges for a concept, not a design: confirm with a structural engineer."));
    return o;
}

std::optional<Quick> quickFromJson(const json::Value& v)
{
    if (!v.isObject() || v.str("system").empty()) return std::nullopt;
    Quick q;
    q.system = v.str("system");
    q.name = v.str("name");
    q.nameZh = v.str("name_zh", q.name);
    q.material = v.str("material");
    q.grid = v.str("grid");
    q.gridName = v.str("grid_name", q.grid);
    q.gridNameZh = v.str("grid_name_zh", q.gridName);
    q.spacingM = v.num("spacing_m");
    q.lengthM = v.num("total_length_m");
    q.members = int(v.num("members"));
    q.nodes = int(v.num("nodes"));
    q.longestPieceM = v.num("longest_piece_m");
    q.longPieces = int(v.num("long_pieces"));
    q.shellMm = v.num("shell_mm");
    if (const json::Value* s = v.get("sizes"); s && s->isArray())
        for (const json::Value& x : s->items) {
            QuickSize z;
            z.name = x.str("name");
            z.nameZh = x.str("name_zh", z.name);
            z.what = x.str("what");
            z.whatZh = x.str("what_zh", z.what);
            z.rule = x.str("rule");
            z.ruleZh = x.str("rule_zh", z.rule);
            z.mm = x.num("mm");
            z.loMm = x.num("lo_mm");
            z.hiMm = x.num("hi_mm");
            z.drawnMm = x.num("drawn_mm", -1);
            z.zone = x.flag("zone");
            q.sizes.push_back(std::move(z));
        }
    if (const json::Value* s = v.get("checks"); s && s->isArray())
        for (const json::Value& x : s->items) {
            QuickCheck c;
            c.id = x.str("id");
            c.label = x.str("label");
            c.labelZh = x.str("label_zh", c.label);
            c.unit = x.str("unit");
            c.value = x.num("value");
            if (const json::Value* m = x.get("min"); m && m->isNumber()) c.lo = m->n;
            if (const json::Value* m = x.get("max"); m && m->isNumber()) c.hi = m->n;
            c.ok = x.flag("ok", true);
            c.over = x.num("over");
            c.text = x.str("text");
            c.textZh = x.str("text_zh", c.text);
            c.advice = x.str("advice");
            c.adviceZh = x.str("advice_zh", c.advice);
            c.basis = x.str("basis");
            c.basisZh = x.str("basis_zh", c.basis);
            if (!c.ok) ++q.failing;
            q.checks.push_back(std::move(c));
        }
    if (const json::Value* p = v.get("panels"); p && p->isObject()) {
        QuickPanels& P = q.panels;
        P.applies = true;
        P.kind = p->str("kind");
        P.panels = int(p->num("panels"));
        P.flat = int(p->num("flat"));
        P.coldBent = int(p->num("cold_bent"));
        P.beyond = int(p->num("beyond"));
        P.maxWarpMm = p->num("max_warp_mm");
        P.maxWarpShare = p->num("max_warp_pct") / 100;
        P.flatShare = p->num("flat_pct", 0.5) / 100;
        P.coldBentShare = p->num("cold_bent_pct", 1.2) / 100;
        P.coldBentMm = p->num("cold_bent_mm", 50);
        P.adviceKey = p->str("advice_key");
        P.advice = p->str("advice");
        P.adviceZh = p->str("advice_zh", P.advice);
    }
    if (const json::Value* n = v.get("notes"); n && n->isArray())
        for (const json::Value& x : n->items) q.notes.push_back(x.s);
    if (const json::Value* n = v.get("notes_zh"); n && n->isArray())
        for (const json::Value& x : n->items) q.notesZh.push_back(x.s);
    return q;
}

// ---------------------------------------------------------------- text

std::string quickLine(const Quick& q, bool zh)
{
    std::string s;
    if (const QuickSize* z = q.zone()) s = (zh ? "大概留 " : "leave about ") + depthText(z->mm);
    if (!s.empty()) s += zh ? "；" : "; ";
    if (q.failing == 0) s += zh ? "各项都在常见范围内" : "every check within the common range";
    else if (zh) s += std::to_string(q.failing) + " 项超出常见范围";
    else s += std::to_string(q.failing) + (q.failing == 1 ? " check" : " checks") + " out of the common range";
    return s;
}

std::string quickReport(const Quick& q, bool zh)
{
    std::string o;
    o += zh ? "快速数字（经验范围，用于方案，不是设计）：\n" : "Quick numbers (empirical ranges for a concept, not a design):\n";
    bool anyZone = false;
    for (const QuickSize& s : q.sizes) {
        if (!s.zone) continue;
        if (!anyZone) o += zh ? "  大概要留：\n" : "  Leave about:\n";
        anyZone = true;
        o += "    " + depthText(s.mm) + (zh ? "  " + s.whatZh + "（" + s.ruleZh + "；" + depthText(s.loMm) + "～" + depthText(s.hiMm) + "）"
                                          : "  " + s.what + " (" + s.rule + "; " + depthText(s.loMm) + "–" + depthText(s.hiMm) + ")");
        if (s.drawnMm > 0) o += zh ? "，画的是 " + depthText(s.drawnMm) : ", drawn at " + depthText(s.drawnMm);
        o += "\n";
    }
    bool other = false;
    for (const QuickSize& s : q.sizes) {
        if (s.zone) continue;
        if (!other) o += zh ? "  其他尺寸：\n" : "  Other sizes:\n";
        other = true;
        o += "    " + (zh ? s.nameZh : s.name) + ": " + depthText(s.mm) + " (" + (zh ? s.ruleZh : s.rule) + ")\n";
    }
    if (!q.checks.empty()) o += zh ? "  检查：\n" : "  Checks:\n";
    for (const QuickCheck& c : q.checks) {
        o += std::string("    ") + (c.ok ? (zh ? "通过  " : "ok    ") : (zh ? "超出  " : "OUT   ")) + (zh ? c.textZh : c.text);
        if (!c.ok && !c.advice.empty()) o += zh ? "：" + c.adviceZh : ": " + c.advice;
        o += "\n";
        // Card 77K: where the range comes from.
        if (!c.basis.empty()) o += std::string(zh ? "          依据：" : "          basis: ") + (zh ? c.basisZh : c.basis) + "\n";
    }
    if (q.panels.applies) {
        const QuickPanels& P = q.panels;
        char b[320];
        if (zh)
            std::snprintf(b, sizeof b, "  嵌板：%d 块，平的 %d，冷弯玻璃范围内 %d，超出 %d；最大翘曲 %.0f 毫米（对角线的 %.1f%%）：", P.panels, P.flat, P.coldBent, P.beyond, P.maxWarpMm,
                          100 * P.maxWarpShare);
        else
            std::snprintf(b, sizeof b, "  Panels: %d, %d flat, %d within cold-bent glass, %d beyond; largest warp %.0f mm (%.1f%% of the diagonal): ", P.panels, P.flat,
                          P.coldBent, P.beyond, P.maxWarpMm, 100 * P.maxWarpShare);
        o += b + (zh ? P.adviceZh : P.advice) + "\n";
        // Card 77K: how cold bending is judged (each panel by its own size).
        const json::Value* d = quickData();
        const json::Value* bs = d && d->get("basis") ? d->get("basis")->get("cold_bent") : nullptr;
        if (bs && P.kind == "glass") o += std::string(zh ? "          依据：" : "          basis: ") + (zh ? bs->str("zh", bs->str("en")) : bs->str("en")) + "\n";
    }
    for (const auto& n : zh ? q.notesZh : q.notes) o += "  " + n + "\n";
    o += "  " + quickLine(q, zh) + "\n";
    return o;
}

// ---------------------------------------------------------------- the card

namespace {

struct Pen {
    DiagramTile* tile;
    void text(double x, double y, const std::string& s, double size, double weight, const DiagramColor& c, bool end = false, double spacing = 0)
    {
        if (s.empty()) return;
        DiagramItem it;
        it.kind = DiagramItem::Kind::Text;
        it.layer = "text";
        it.center = ON_2dPoint(x, y);
        it.text = s;
        it.size = size;
        it.weight = weight;
        it.fill = true;
        it.fillColor = c;
        it.anchorEnd = end;
        it.letterSpacing = spacing;
        tile->items.push_back(std::move(it));
    }
    void rect(double x, double y, double w, double h, const DiagramColor& c, double opacity = 1, const std::string& layer = "fill")
    {
        if (w <= 0 || h <= 0) return;
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = layer;
        it.rings = {{ON_2dPoint(x, y), ON_2dPoint(x + w, y), ON_2dPoint(x + w, y + h), ON_2dPoint(x, y + h)}};
        it.fill = true;
        it.fillColor = c;
        it.fillOpacity = opacity;
        tile->items.push_back(std::move(it));
    }
    void line(double x0, double y0, double x1, double y1, const DiagramColor& c, double width, std::vector<double> dash = {})
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polyline;
        it.layer = "line";
        it.rings = {{ON_2dPoint(x0, y0), ON_2dPoint(x1, y1)}};
        it.stroke = true;
        it.strokeColor = c;
        it.width = width;
        it.dash = std::move(dash);
        tile->items.push_back(std::move(it));
    }
    void dot(double x, double y, double r, const DiagramColor& fill, const DiagramColor* ring = nullptr)
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = "mark";
        std::vector<ON_2dPoint> c;
        for (int i = 0; i < 16; ++i) c.push_back(ON_2dPoint(x + r * std::cos(i * ON_PI / 8), y + r * std::sin(i * ON_PI / 8)));
        it.rings = {c};
        it.fill = true;
        it.fillColor = fill;
        if (ring) {
            it.stroke = true;
            it.strokeColor = *ring;
            it.width = 1;
        }
        tile->items.push_back(std::move(it));
    }
    static double width(const std::string& s, double size, double spacing = 0)
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Text;
        it.text = s;
        it.size = size;
        it.letterSpacing = spacing;
        const ON_BoundingBox b = it.box();
        return b.IsValid() ? b.m_max.x - b.m_min.x : 0;
    }
};

std::vector<std::string> wrap(const std::string& s, double size, double w)
{
    std::vector<std::string> lines;
    std::string cur;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = i;
        // A CJK character is a word of its own (lead bytes from U+3000 up); dashes and other symbols stay in their word.
        const unsigned char c = (unsigned char)s[i];
        if (c >= 0xE3) j = i + (c < 0xF0 ? 3 : 4);
        else {
            while (j < s.size() && s[j] != ' ' && (unsigned char)s[j] < 0xE3) ++j;
            if (j < s.size() && s[j] == ' ') ++j;
        }
        j = std::min(j, s.size());
        const std::string word = s.substr(i, j - i);
        // A margin: the estimate runs short for wide (monospaced) faces.
        if (!cur.empty() && Pen::width(cur + word, size) > 0.86 * w) {
            while (!cur.empty() && cur.back() == ' ') cur.pop_back();
            lines.push_back(cur);
            cur.clear();
        }
        cur += word;
        i = j;
    }
    while (!cur.empty() && cur.back() == ' ') cur.pop_back();
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

std::string upper(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        if ((unsigned char)c < 0x80) c = char(std::toupper((unsigned char)c));
    return o;
}

std::string materialWord(const std::string& m, bool zh)
{
    if (!zh) return m;
    static const std::map<std::string, std::string> z = {{"steel", "钢"}, {"timber", "木"}, {"concrete", "混凝土"}, {"membrane", "膜"}, {"cable", "索"}, {"glass", "玻璃"}};
    auto it = z.find(m);
    return it == z.end() ? m : it->second;
}

// The short name (without its bracket).
std::string shortName(const std::string& n)
{
    const size_t b = n.find(" (");
    const size_t bz = n.find("（");
    return n.substr(0, std::min(b, bz));
}

}  // namespace

DiagramStyle darkCardStyle(const DiagramStyle& light)
{
    DiagramStyle d = light;
    d.colors["paper"] = DiagramColor::parse("#1d1f1e");
    d.colors["ink"] = DiagramColor::parse("#ecebe6");
    d.colors["ink2"] = DiagramColor::parse("#a4a8a2");
    d.colors["line"] = DiagramColor::parse("#454945");
    d.colors["side_light"] = DiagramColor::parse("#393c3a");
    d.colors["side_dark"] = DiagramColor::parse("#5d625d");
    d.colors["op"] = DiagramColor::parse("#F0603F");
    return d;
}

arch::schedule::CardLayout card(const Quick& q, const DiagramStyle& st, const QuickCardOptions& o)
{
    arch::schedule::CardLayout out;
    DiagramTile& tile = out.tile;
    tile.w = o.width;
    Pen pen{&tile};
    const bool zh = o.zh;
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), rule = st.color("line"), red = st.color("op"), paper = st.color("paper");
    const DiagramColor grey = st.color("side_dark"), pale = st.color("side_light");
    const double M = 16, W = o.width, right = W - M;
    const double spaced = zh ? 0 : 0.8;
    double y = o.panel ? 10 : 18;
    auto header = [&](const std::string& s, const std::string& rightText = {}) {
        pen.text(M, y + 10, s, 8, 600, ink2, false, spaced);
        if (!rightText.empty()) pen.text(right, y + 10, rightText, 8, 400, ink2, true);
        y += 18;
    };
    auto hair = [&] {
        pen.line(M, y, right, y, rule, 0.75);
        y += 10;
    };
    auto para = [&](const std::string& s, double size, const DiagramColor& c, double weight = 400, double x = -1) {
        const double x0 = x < 0 ? M : x;
        for (const auto& l : wrap(s, size, right - x0)) {
            pen.text(x0, y + size * 0.9, l, size, weight, c);
            y += size * 1.42;
        }
    };

    // ---- the band
    if (!o.panel) {
        pen.text(M, y + 6, o.title.empty() ? (zh ? "结构 · 快速数字" : "STRUCTURE · QUICK NUMBERS") : o.title, 8, 700, ink2, false, zh ? 0 : 0.1 * 8);
        y += 16;
    }
    para(shortName(zh ? q.nameZh : q.name), 13, ink, 700);
    {
        std::string sub = materialWord(q.material, zh) + " · " + shortName(zh ? q.gridNameZh : q.gridName);
        if (q.spacingM > 0) sub += zh ? " · 间距 " + fmt(q.spacingM < 10 ? "%.1f 米" : "%.0f 米", q.spacingM) : " · " + fmt(q.spacingM < 10 ? "%.1f m" : "%.0f m", q.spacingM);
        y += 1;
        para(sub, 9, ink2);
        y += 4;
    }
    hair();

    // ---- what to leave: the main number and a section of the zone
    if (const QuickSize* z = q.zone()) {
        pen.text(M, y + 10, zh ? "大概要留" : "LEAVE ABOUT", 8, 600, ink2, false, spaced);
        const std::string t = depthText(z->mm);
        const size_t sp = t.find(' ');
        const std::string num = t.substr(0, sp), unit = sp == std::string::npos ? "" : t.substr(sp + 1);
        pen.text(M - 1, y + 44, num, 28, 600, ink);
        pen.text(M + Pen::width(num, 28) + 3, y + 44, zh ? (unit == "mm" ? "毫米" : "米") : unit, 12, 400, ink2);
        // A small section on the right: the zone between two lines (ceiling, roof), the range dashed.
        const double sx0 = right - 92, sx1 = right, top = y + 12, h = 36;
        const double maxMm = std::max(z->hiMm, z->mm) * 1.05;
        const double hz = h * z->mm / maxMm, hlo = h * z->loMm / maxMm, hhi = h * z->hiMm / maxMm;
        pen.rect(sx0, top + h - hz, sx1 - sx0, hz, grey, 0.55);
        pen.line(sx0, top + h - hz, sx1, top + h - hz, ink, 1.4);
        pen.line(sx0, top + h, sx1, top + h, ink, 1.4);
        if (z->hiMm > z->loMm * 1.02) {
            pen.line(sx0, top + h - hhi, sx1, top + h - hhi, ink2, 0.6, {2, 2});
            pen.line(sx0, top + h - hlo, sx1, top + h - hlo, ink2, 0.6, {2, 2});
        }
        pen.line(sx0 - 5, top + h - hz, sx0 - 5, top + h, ink, 0.8);
        pen.line(sx0 - 7, top + h - hz, sx0 - 3, top + h - hz, ink, 0.8);
        pen.line(sx0 - 7, top + h, sx0 - 3, top + h, ink, 0.8);
        y += 54;
        const bool fixedRule = z->rule.find(" of ") == std::string::npos;  // "70–120 mm usual" says its range already
        para((zh ? z->whatZh : z->what) + (zh ? "；" : "; ") + (zh ? z->ruleZh : z->rule) +
                 (fixedRule ? std::string() : (zh ? "，常见 " : ", usually ") + depthText(z->loMm) + (zh ? "～" : "–") + depthText(z->hiMm)),
             8.5, ink2);
        if (z->drawnMm > 0) {
            para((zh ? "画的是 " : "Drawn at ") + depthText(z->drawnMm) + (zh ? "：网格放不下这么高的杆件（放大网格或做成双层）" : ": the grid is too fine for members this deep (a larger grid or two layers)"), 8.5,
                 ink2);
        }
        y += 4;
        hair();
    }

    // ---- the other sizes, each against its usual range
    {
        std::vector<const QuickSize*> rest;
        for (const QuickSize& s : q.sizes)
            if (s.mm > 0 && &s != q.zone()) rest.push_back(&s);
        if (!rest.empty()) {
            header(zh ? "尺寸" : "SIZES", zh ? "常见范围" : "usual range");
            for (const QuickSize* s : rest) {
                // The name and the value; under them the rule, and the usual range as a short bar with the value on it.
                pen.text(M, y + 11, zh ? s->nameZh : s->name, 9.5, 400, ink);
                pen.text(right, y + 12, depthText(s->mm), 11, 500, ink, true);
                const double bx0 = right - 56, bx1 = right;
                const double lo = std::min(s->loMm, s->mm), hi = std::max(s->hiMm, s->mm);
                y += 16;
                if (hi > lo * 1.01) {
                    const double yy = y + 5;
                    pen.line(bx0, yy, bx1, yy, rule, 2.2);
                    const double t = (s->mm - lo) / (hi - lo);
                    pen.dot(bx0 + t * (bx1 - bx0), yy, 2.6, ink);
                }
                const double y0 = y;
                for (const auto& l : wrap(zh ? s->ruleZh.substr(0, s->ruleZh.find("，")) : s->rule.substr(0, s->rule.find(", by")), 7.5, bx0 - 10 - M)) {
                    pen.text(M, y + 8, l, 7.5, 400, ink2);
                    y += 10.5;
                }
                y = std::max(y, y0 + 10.5) + 4;
            }
            y += 2;
            hair();
        }
    }

    // ---- the checks
    if (!q.checks.empty()) {
        header(zh ? "检查" : "CHECKS", zh ? "常见范围" : "common range");
        for (const QuickCheck& c : q.checks) {
            const bool bad = !c.ok;
            const double y0 = y;
            pen.text(M, y + 12, zh ? c.labelZh : c.label, 10, 400, ink);
            pen.text(right, y + 13, c.id == "rise_span" ? ratioText(c.value) : valueText(c.id, c.value, zh), 13, 500, bad ? red : ink, true);
            // A gauge: the common range pale, the value a dot (red outside).
            const double gx0 = M + 112, gx1 = right - 64;
            double lo = c.lo ? *c.lo : 0, hi = c.hi ? *c.hi : *c.lo * 2;
            double a = c.lo && !c.hi ? lo * 0.5 : 0, b = c.hi ? hi * 1.5 : hi;
            if (c.lo && c.hi) a = lo * 0.6, b = hi * 1.3;
            if (c.lo && !c.hi) b = std::max(b, c.value * 1.15);  // an open top: the value always on the gauge
            b = std::max(b, a + 1e-9);
            auto X = [&](double v) { return gx0 + (gx1 - gx0) * std::clamp((v - a) / (b - a), 0.0, 1.0); };
            const double gy = y + 8.5;
            pen.line(gx0, gy, gx1, gy, rule, 1);
            pen.line(X(c.lo ? lo : a), gy, X(c.hi ? hi : b), gy, grey, 3);
            const bool off = c.value > b || c.value < a;
            pen.dot(X(c.value), gy, bad ? 3.2 : 2.6, bad ? red : ink);
            if (off) pen.text(c.value > b ? gx1 + 7 : gx0 - 3, gy + 3, c.value > b ? "›" : "‹", 9, 600, bad ? red : ink2, c.value < a);
            y += 18;
            std::string under = rangeText(c, zh);
            if (bad) {
                const double ref = c.over > 0 ? *c.hi : *c.lo;
                const double pct = ref > 0 ? 100 * std::fabs(c.over) / ref : 0;
                const std::string by = zh ? std::string(c.over > 0 ? "超出 " : "少 ") + overText(c.id, std::fabs(c.over), true) + fmt("（%.0f%%）", pct)
                                          : std::string(c.over > 0 ? "over by " : "under by ") + overText(c.id, std::fabs(c.over), false) + fmt(" (%.0f%%)", pct);
                pen.text(right, y + 7, by, 8.5, 600, red, true);
            }
            pen.text(M, y + 7, under, 8.5, 400, ink2);
            y += 13;
            if (bad && !c.advice.empty()) {
                y += 1;
                para(zh ? c.adviceZh : c.advice, 8.5, ink, 400, M + 10);
            }
            if (bad) pen.rect(0, y0, 3, y - y0 - 2, red, 1, "mark");
            y += 5;
        }
        y += 1;
        hair();
    }

    // ---- panels
    if (q.panels.applies && q.panels.panels > 0) {
        const QuickPanels& P = q.panels;
        header(zh ? "嵌板平不平" : "PANELS", zh ? std::to_string(P.panels) + " 块" : std::to_string(P.panels) + " panels");
        const double bw = right - M;
        double x = M;
        auto seg = [&](int n, const DiagramColor& c) {
            const double len = bw * double(n) / double(P.panels);
            pen.rect(x, y, std::max(0.0, len - (n > 0 ? 1 : 0)), 10, c);
            x += len;
        };
        seg(P.flat, pale);
        seg(P.coldBent, grey);
        seg(P.beyond, red);
        pen.line(M, y, right, y, rule, 0.5);
        pen.line(M, y + 10, right, y + 10, rule, 0.5);
        y += 18;
        struct Key {
            const char *en, *zh;
            int n;
            DiagramColor c;
        };
        const Key keys[] = {{"flat", "平的", P.flat, pale}, {"cold-bent", "冷弯范围内", P.coldBent, grey}, {"beyond", "超出", P.beyond, P.beyond > 0 ? red : rule}};
        double kx = M;
        for (const Key& k : keys) {
            pen.rect(kx, y, 8, 8, k.c);
            if (&k == &keys[0]) {
                DiagramItem fr;
                fr.kind = DiagramItem::Kind::Polygon;
                fr.layer = "line";
                fr.rings = {{ON_2dPoint(kx, y), ON_2dPoint(kx + 8, y), ON_2dPoint(kx + 8, y + 8), ON_2dPoint(kx, y + 8)}};
                fr.stroke = true;
                fr.strokeColor = rule;
                fr.width = 0.6;
                tile.items.push_back(fr);
            }
            const std::string label = std::string(zh ? k.zh : k.en) + " " + std::to_string(k.n);
            pen.text(kx + 12, y + 7.5, label, 8.5, k.c == red && k.n > 0 ? 600 : 400, k.c == red && k.n > 0 ? red : ink);
            kx += 12 + Pen::width(label, 8.5) + 12;
        }
        y += 16;
        if (P.flat == P.panels) {
            para(zh ? P.adviceZh : P.advice, 8.5, ink);
            y += 3;
            hair();
        } else {
        pen.text(M, y + 8, zh ? "最大翘曲" : "Largest warp", 9.5, 400, ink);
        pen.text(right, y + 9, fmt("%.0f", P.maxWarpMm) + (zh ? " 毫米" : " mm"), 11, 500, P.beyond > 0 ? red : ink, true);
        y += 14;
        y += 2;
        para(zh ? fmt("对角线的 %.1f%%", 100 * P.maxWarpShare) + fmt("；最大的板冷弯约 %.0f 毫米以内（按板扭转的应力）", P.coldBentMm)
                : fmt("%.1f%% of the diagonal", 100 * P.maxWarpShare) + fmt("; the largest panel cold-bends to about %.0f mm (by its twisting stress)", P.coldBentMm),
             8, ink2);
        y += 3;
        para(zh ? P.adviceZh : P.advice, 8.5, ink);
        y += 3;
        hair();
        }
    }

    // ---- totals
    {
        std::string t = zh ? fmt("构件 %.0f 米", q.lengthM) : fmt("%.0f m of members", q.lengthM);
        if (q.nodes > 0) t += zh ? " · " + std::to_string(q.nodes) + " 个节点" : " · " + std::to_string(q.nodes) + " nodes";
        if (q.shellMm > 0) t += zh ? fmt(" · 壳厚 %.0f 毫米", q.shellMm) : fmt(" · shell %.0f mm", q.shellMm);
        pen.text(M, y + 8, t, 8.5, 400, ink2);
        y += 14;
    }
    for (const auto& n : zh ? q.notesZh : q.notes) {
        if (n.rfind("Drawn at", 0) == 0 || n.rfind("画的是", 0) == 0) continue;  // said with the zone
        para(n, 8, ink2);
    }

    // ---- the closing band
    y += 4;
    pen.line(M, y, right, y, ink, 1);
    y += 6;
    const std::string status = q.failing == 0 ? (zh ? "都在常见范围内" : "all within range")
                                              : zh ? std::to_string(q.failing) + " 项超出" : std::to_string(q.failing) + (q.failing == 1 ? " out of range" : " out of range");
    const double sw = Pen::width(status, 9) + (q.failing ? 14 : 0);
    const double capW = right - M - sw - 10;
    const std::string cap = zh ? "经验范围，用于方案，不是设计；需结构工程师确认。" : "Empirical ranges for a concept, not a design. Confirm with a structural engineer.";
    const double y0 = y;
    for (const auto& l : wrap(cap, 8, capW)) {
        pen.text(M, y + 9, l, 8, 400, ink2);
        y += 11.5;
    }
    if (q.failing > 0) {
        pen.rect(right - sw, y0 + 1, sw, 15, red, 1, "mark");
        pen.text(right - 7, y0 + 11.5, status, 9, 600, paper, true);
    } else {
        pen.text(right, y0 + 10, status, 9, 500, ink2, true);
    }
    y = std::max(y, y0 + 18) + 8;
    out.height = y;
    tile.h = y;
    tile.drawingBottom = y;
    return out;
}

DiagramSheet cardSheet(const std::vector<Quick>& qs, const DiagramStyle& style, const QuickCardOptions& o)
{
    DiagramSheet s;
    s.style = &style;
    s.kind = DiagramKind::Steps;
    const double gap = 14;
    double x = 0, h = 0;
    std::vector<arch::schedule::CardLayout> cards;
    for (const Quick& q : qs) cards.push_back(card(q, style, o));
    for (const auto& c : cards) h = std::max(h, c.height);
    int i = 0;
    for (auto& c : cards) {
        DiagramTile t = std::move(c.tile);
        t.index = i++;
        // The items are in sheet units from the tile's corner: move them over.
        for (DiagramItem& it : t.items) {
            it.center.x += x;
            for (auto& ring : it.rings)
                for (ON_2dPoint& p : ring) p.x += x;
        }
        t.x = x;
        t.y = 0;
        t.h = h;
        t.drawingBottom = h;
        s.tiles.push_back(std::move(t));
        x += o.width + gap;
    }
    s.width = std::max(o.width, x - gap);
    s.height = std::ceil(h);
    return s;
}

}  // namespace dn::structure

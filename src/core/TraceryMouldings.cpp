// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48A: moulding profiles as construction step graphs, stacked into one closed section and swept along a curve
// (core/TraceryMouldings.h, docs/commands/arches_mouldings.md).
#include "core/TraceryMouldings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>

#include "core/Sweep.h"
#include "core/SurfaceTools.h"

namespace dn::tracery {

namespace {

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

std::string squash(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '-' || c == '_' || c == ' '; }), s.end());
    return s;
}

std::string trim(const std::string& s)
{
    const size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t") - b + 1);
}

}  // namespace

const std::vector<std::string>& mouldingKinds()
{
    static const std::vector<std::string> k = {"fillet", "band", "bevel", "ovolo", "cavetto", "cyma_recta", "cyma_reversa", "torus", "scotia"};
    return k;
}

const std::vector<std::string>& mouldingProfiles()
{
    static const std::vector<std::string> p = [] {
        std::vector<std::string> v = {"cornice", "base"};
        for (const std::string& k : mouldingKinds()) v.push_back(k);
        return v;
    }();
    return p;
}

std::string canonicalMoulding(const std::string& name)
{
    static const std::map<std::string, std::string> alias = {
        {"cornice", "cornice"},   {"base", "base"},          {"attic", "base"},           {"plinth", "base"},
        {"fillet", "fillet"},     {"listel", "fillet"},      {"flat", "fillet"},          {"band", "band"},
        {"fascia", "band"},       {"corona", "band"},        {"bevel", "bevel"},          {"chamfer", "bevel"},
        {"ovolo", "ovolo"},       {"quarterround", "ovolo"}, {"echinus", "ovolo"},        {"cavetto", "cavetto"},
        {"cove", "cavetto"},      {"cymarecta", "cyma_recta"}, {"ogee", "cyma_recta"},    {"cyma", "cyma_recta"},
        {"cymareversa", "cyma_reversa"}, {"reverseogee", "cyma_reversa"}, {"torus", "torus"}, {"roll", "torus"},
        {"scotia", "scotia"},     {"trochilus", "scotia"},
    };
    auto it = alias.find(squash(name));
    return it == alias.end() ? std::string() : it->second;
}

double usualHeight(const std::string& kind)
{
    static const std::map<std::string, double> h = {{"fillet", 0.15}, {"band", 1.0},   {"bevel", 0.3},  {"ovolo", 0.5},  {"cavetto", 0.5},
                                                     {"cyma_recta", 0.7}, {"cyma_reversa", 0.6}, {"torus", 0.5}, {"scotia", 0.36}};
    auto it = h.find(kind);
    return it == h.end() ? 0.5 : it->second;
}

std::string profileStack(const std::string& profile)
{
    const std::string p = canonicalMoulding(profile);
    // Our own compositions in modules (a cornice about as deep as it is high; a wall base after the Attic pattern).
    if (p == "cornice")
        return "fillet:0.15,cyma_reversa:0.5,fillet:0.1:0.05,ovolo:0.5,fillet:0.12:0.05,band:1:1.1,fillet:0.12:0.06,cyma_recta:0.7:0.05,fillet:0.15:0.05";
    if (p == "base")
        return "band:0.6:1.6,torus:0.5:-0.25,fillet:0.08:-0.05,scotia:0.36,fillet:0.06,torus:0.36:-0.18,fillet:0.1:-0.1";
    // one member alone: on a level step out from the wall where it would otherwise lie flat against it
    if (p == "fillet" || p == "band" || p == "scotia") return p + ":" + num(usualHeight(p)) + ":" + num(std::max(0.15, usualHeight(p) / 3));
    if (!p.empty()) return p + ":" + num(usualHeight(p));
    return {};
}

bool readStack(const std::string& text, std::vector<MouldingMember>& out, std::string* why)
{
    out.clear();
    std::string t = trim(text);
    if (t.empty()) {
        if (why) *why = "an empty stack";
        return false;
    }
    if (t.find(':') == std::string::npos && t.find(',') == std::string::npos) {  // a profile's name
        const std::string st = profileStack(t);
        if (!st.empty()) t = st;
    }
    std::stringstream in(t);
    std::string part;
    while (std::getline(in, part, ',')) {
        part = trim(part);
        if (part.empty()) continue;
        std::vector<std::string> f;
        std::stringstream ps(part);
        for (std::string x; std::getline(ps, x, ':');) f.push_back(trim(x));
        MouldingMember m;
        m.kind = canonicalMoulding(f[0]);
        if (m.kind.empty() || m.kind == "cornice" || m.kind == "base") {
            if (why) *why = "'" + f[0] + "' is not a member (fillet, band, bevel, ovolo, cavetto, cyma_recta, cyma_reversa, torus, scotia)";
            return false;
        }
        auto number = [&](size_t i, double& v) {
            if (i >= f.size() || f[i].empty()) return true;
            char* end = nullptr;
            v = std::strtod(f[i].c_str(), &end);
            return end && *end == 0;
        };
        m.height = usualHeight(m.kind);
        if (!number(1, m.height) || !number(2, m.step) || f.size() > 3) {
            if (why) *why = "'" + part + "': write KIND[:HEIGHT[:STEP]] (modules)";
            return false;
        }
        if (!(m.height > 0)) {
            if (why) *why = "'" + part + "': a height above 0";
            return false;
        }
        out.push_back(m);
    }
    if (out.empty()) {
        if (why) *why = "an empty stack";
        return false;
    }
    if (out.size() > 40) {
        if (why) *why = "at most 40 members";
        return false;
    }
    return true;
}

std::string stackText(const std::vector<MouldingMember>& members)
{
    std::string s;
    for (const MouldingMember& m : members) s += (s.empty() ? "" : ",") + m.kind + ":" + num(m.height) + (m.step != 0 ? ":" + num(m.step) : "");
    return s;
}

std::optional<std::string> mouldingText(const MouldingSpec& s, std::string* why)
{
    auto no = [&](const std::string& w) -> std::optional<std::string> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (!(s.module > 0)) return no("the module must be more than 0");
    std::vector<MouldingMember> members;
    std::string src = s.stack.empty() ? s.profile : s.stack;
    if (s.stack.empty() && profileStack(s.profile).empty()) return no("no profile '" + s.profile + "' (cornice, base, or a member: ovolo, cavetto, cyma_recta ...)");
    if (!readStack(src, members, why)) return std::nullopt;
    std::ostringstream o;
    o << "# moulding section (card 48A): " << stackText(members) << " (heights and steps in modules)\n";
    o << "m = number " << num(s.module) << "  # the module\n";
    o << "O = point " << num(s.at.x) << " " << num(s.at.y) << "  # the wall, at the bottom of the section\n";
    std::string cur = "O";
    double x = 0;      // the projection so far, in modules
    double reach = 0;  // the furthest out any member goes
    std::vector<std::string> loop;
    for (size_t k = 0; k < members.size(); ++k) {
        const MouldingMember& mm = members[k];
        const std::string i = std::to_string(k + 1);
        const std::string h = num(mm.height);
        if (mm.step != 0) {
            x += mm.step;
            if (x < -1e-9) return no("member " + i + " (" + mm.kind + ") steps in behind the wall");
            o << "T" << i << " = polar " << cur << " m*" << num(std::fabs(mm.step)) << " " << (mm.step > 0 ? 0 : 180) << "  # a level step "
              << (mm.step > 0 ? "out" : "in") << "\n";
            const std::string seg = k == 0 ? "bottom" : "t" + i;
            o << seg << ": segment " << cur << " T" << i << "\n";
            loop.push_back(seg);
            cur = "T" + i;
        }
        const std::string C = "C" + i, D = "D" + i, J = "J" + i, E = "E" + i, K = "K" + i, L = "L" + i, P = "m" + i;
        const std::string& k_ = mm.kind;
        o << "# " << i << ": " << k_ << ", " << h << " high\n";
        if (k_ == "fillet" || k_ == "band") {
            o << E << " = polar " << cur << " m*" << h << " 90\n";
            o << P << ": segment " << cur << " " << E << "\n";
            loop.push_back(P);
        } else if (k_ == "bevel") {
            o << E << " = polar " << cur << " m*" << h << "*sqrt(2) 45\n";
            o << P << ": segment " << cur << " " << E << "\n";
            loop.push_back(P);
            x += mm.height;
        } else if (k_ == "ovolo" || k_ == "cavetto") {
            const bool convex = k_ == "ovolo";
            o << C << " = polar " << cur << " m*" << h << " " << (convex ? 90 : 0) << "  # the centre " << (convex ? "above" : "out from") << " the start\n";
            o << E << " = polar " << C << " m*" << h << " " << (convex ? 0 : 90) << "\n";
            o << K << " = circle " << C << " " << cur << "\n";
            o << P << ": arc " << K << " from " << cur << " to " << E << " short\n";
            loop.push_back(P);
            x += mm.height;
        } else if (k_ == "cyma_recta" || k_ == "cyma_reversa") {
            const bool recta = k_ == "cyma_recta";
            const std::string r = "m*" + h + "/2";
            o << C << " = polar " << cur << " " << r << " " << (recta ? 90 : 0) << "  # the " << (recta ? "convex" : "concave") << " lower quarter's centre\n";
            o << J << " = polar " << C << " " << r << " " << (recta ? 0 : 90) << "  # the turn of the curve\n";
            o << D << " = polar " << J << " " << r << " " << (recta ? 0 : 90) << "  # the upper quarter's centre, on the same line: tangent\n";
            o << E << " = polar " << D << " " << r << " " << (recta ? 90 : 0) << "\n";
            o << K << " = circle " << C << " " << cur << "\n";
            o << L << " = circle " << D << " " << J << "\n";
            o << P << "a: arc " << K << " from " << cur << " to " << J << " short\n";
            o << P << "b: arc " << L << " from " << J << " to " << E << " short\n";
            loop.push_back(P + "a");
            loop.push_back(P + "b");
            x += mm.height;
        } else if (k_ == "torus") {
            const std::string r = "m*" + h + "/2";
            o << C << " = polar " << cur << " " << r << " 90\n";
            o << E << " = polar " << C << " " << r << " 90\n";
            o << K << " = circle " << C << " " << cur << "\n";
            o << P << ": arc " << K << " from " << cur << " to " << E << " ccw  # the half round standing out\n";
            loop.push_back(P);
        } else if (k_ == "scotia") {
            const std::string r1 = "m*" + h + "*2/3", r2 = "m*" + h + "/3";
            o << C << " = polar " << cur << " " << r1 << " 90  # the larger lower quarter's centre\n";
            o << J << " = polar " << C << " " << r1 << " 180  # the deepest point\n";
            o << D << " = polar " << J << " " << r2 << " 0  # the smaller upper quarter's centre: tangent at the deepest point\n";
            o << E << " = polar " << D << " " << r2 << " 90\n";
            o << K << " = circle " << C << " " << cur << "\n";
            o << L << " = circle " << D << " " << J << "\n";
            o << P << "a: arc " << K << " from " << cur << " to " << J << " short\n";
            o << P << "b: arc " << L << " from " << J << " to " << E << " short\n";
            loop.push_back(P + "a");
            loop.push_back(P + "b");
            x -= mm.height / 3;
            if (x < -1e-9) return no("member " + i + " (scotia) cuts in behind the wall");
        }
        reach = std::max(reach, x + (k_ == "torus" ? mm.height / 2 : 0));
        cur = E;
    }
    if (reach < 1e-9) return no("the section lies flat on the wall: give it a step out");
    if (x > 1e-9) {
        o << "W = xy x(O) y(" << cur << ")  # the top, back at the wall\n";
        o << "top: segment " << cur << " W\n";
        o << "wall: segment W O\n";
        loop.push_back("top");
    } else
        o << "wall: segment " << cur << " O  # it ends on the wall\n";
    loop.push_back("wall");
    o << "section: loop";
    for (const std::string& p : loop) o << " " << p;
    o << "\n";
    return o.str();
}

std::optional<Graph> mouldingGraph(const MouldingSpec& s, const std::string& name, std::string* why)
{
    auto text = mouldingText(s, why);
    if (!text) return std::nullopt;
    return fromText(*text, name, why);
}

std::optional<SectionSize> sectionSize(const Graph& g, const Evaluation& e)
{
    const ProductResult* p = e.product("section");
    const Value* o = nullptr;
    for (const auto& [n, r] : e.items)
        if (n == "O") o = &r.value;
    if (!p || p->status != Status::Ok || p->curves.empty() || !o) return std::nullopt;
    (void)g;
    double x1 = -1e300, y1 = -1e300;
    for (const ProductCurve& c : p->curves[0].parts) {
        if (c.isArc)
            for (int k = 0; k <= 32; ++k) {
                const double a = c.a0 + c.sweep * k / 32;
                x1 = std::max(x1, c.c.x + c.r * std::cos(a));
                y1 = std::max(y1, c.c.y + c.r * std::sin(a));
            }
        else {
            x1 = std::max({x1, c.p0.x, c.p1.x});
            y1 = std::max({y1, c.p0.y, c.p1.y});
        }
    }
    return SectionSize{y1 - o->p.y, x1 - o->p.x};
}

bool sectionPlaneAt(const ON_Curve& path, bool left, const ON_3dVector& upIn, ON_Plane& out)
{
    ON_3dVector up = upIn;
    if (!up.Unitize()) return false;
    const ON_3dPoint p = path.PointAtStart();
    ON_3dVector t = path.TangentAt(path.Domain()[0]);
    t = t - (t * up) * up;
    if (!t.Unitize()) return false;
    ON_3dVector side = left ? ON_CrossProduct(up, t) : ON_CrossProduct(t, up);
    if (!side.Unitize()) return false;
    out = ON_Plane(p, side, up);
    return out.IsValid();
}

namespace {

// A flat face over one closed open edge of `b`, trimmed by that edge itself. False when the edge is not closed and flat.
bool capEdge(ON_Brep& b, int ei, double tol)
{
    const ON_BrepEdge& e = b.m_E[ei];
    if (e.m_vi[0] != e.m_vi[1]) return false;
    ON_NurbsCurve c3;
    if (!e.GetNurbForm(c3)) return false;
    ON_Plane plane;
    if (!c3.IsPlanar(&plane, std::max(tol, 1e-9))) return false;
    // the edge in the plane's coordinates (exact for a planar curve: an affine map of its control points)
    auto flat = [&](const ON_Plane& pl) {
        ON_NurbsCurve c2(c3);
        ON_Xform to;
        to.ChangeBasis(ON_xy_plane, pl);
        c2.Transform(to);
        for (int i = 0; i < c2.CVCount(); ++i) {
            ON_4dPoint cv;
            c2.GetCV(i, cv);
            cv.z = 0;
            c2.SetCV(i, cv);
        }
        c2.ChangeDimension(2);
        return c2;
    };
    ON_NurbsCurve c2 = flat(plane);
    double area = 0;
    for (int k = 0; k < 400; ++k) {
        const ON_3dPoint a = c2.PointAt(c2.Domain().ParameterAt(k / 400.0)), q = c2.PointAt(c2.Domain().ParameterAt((k + 1) / 400.0));
        area += a.x * q.y - q.x * a.y;
    }
    if (area < 0) {  // the outer loop runs anticlockwise on its surface: turn the plane over
        plane.yaxis = -plane.yaxis;
        plane.UpdateEquation();
        c2 = flat(plane);
    }
    ON_BoundingBox bb = c2.BoundingBox();
    const double pad = 0.01 * bb.Diagonal().Length() + tol;
    auto* ps = new ON_PlaneSurface(plane);
    ps->SetExtents(0, ON_Interval(bb.m_min.x - pad, bb.m_max.x + pad), true);
    ps->SetExtents(1, ON_Interval(bb.m_min.y - pad, bb.m_max.y + pad), true);
    const int si = b.AddSurface(ps);
    ON_BrepFace& f = b.NewFace(si);
    ON_BrepLoop& loop = b.NewLoop(ON_BrepLoop::outer, f);
    const int c2i = b.AddTrimCurve(new ON_NurbsCurve(c2));
    ON_BrepTrim& t = b.NewTrim(b.m_E[ei], false, loop, c2i);
    t.m_type = ON_BrepTrim::mated;
    t.m_tolerance[0] = t.m_tolerance[1] = tol;
    return true;
}

}  // namespace

std::unique_ptr<ON_Brep> sweepSection(const ON_Curve& section, const ON_Curve& path, const ON_3dVector& up, double tol, std::string* why)
{
    if (!section.IsClosed()) {
        if (why) *why = "the section is not closed";
        return nullptr;
    }
    const bool closed = path.IsClosed();
    SweepResult r = sweep1(path, {&section}, SweepFrame::Roadlike, closed, up, tol, 0.01);
    if (!r.brep) {
        if (why) *why = r.error.empty() ? "the sweep did not go" : r.error;
        return nullptr;
    }
    std::unique_ptr<ON_Brep> b = std::move(r.brep);
    if (!b->IsSolid()) {
        // An open path: its two ends are the section's own closed edges. Each gets a flat face trimmed by that very
        // edge (shared, so the solid closes without welding a copy of it).
        int naked = 0, capped = 0;
        const int edges = b->m_E.Count();
        for (int ei = 0; ei < edges; ++ei) {
            if (b->m_E[ei].m_ti.Count() != 1) continue;
            ++naked;
            if (capEdge(*b, ei, tol)) ++capped;
        }
        b->SetTrimTypeFlags(true);
        b->SetTrimIsoFlags();
        orientFaces(*b);
        finishSolid(*b);
        if (!b->IsSolid() || !b->IsValid()) {
            if (why) *why = "the swept moulding did not close into a solid (" + std::to_string(naked) + " open edges, " + std::to_string(capped) + " capped)";
            return nullptr;
        }
    }
    return b;
}

}  // namespace dn::tracery

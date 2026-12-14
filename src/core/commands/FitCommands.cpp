// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FIT (docs/commands/fit_to_reference.md): tools for fitting a SubD to a 3D reference.
// ExtractFeatureLines (FIT-A): a reference mesh's sharp edges, ridges and valleys as clean curves (core/FeatureLines.h).
// SnapLoopToCurve (FIT-B): a picked SubD edge loop or run laid onto a curve (its smooth surface along the curve) and
// creased, so ProjectToTarget then keeps it (KeepCreases, Hold=).
// Options are typed Name=Value; with none the commands work on the selection.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/FeatureLines.h"
#include "core/Likeness.h"
#include "core/FitDeviation.h"
#include "core/PointInput.h"
#include "core/QuadRemesh.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }
bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "true" || l == "on" || l == "y" || l == "1";
}
std::vector<int> intList(const std::string& s)
{
    std::vector<int> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == '[' || c == ']' || c == ';') c = ' ';
    std::istringstream in(t);
    int v;
    while (in >> v) out.push_back(v);
    return out;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

// Name=Value options, typed with the name or at the prompt; Enter runs.
class OptionCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ctx.optionsWaiting || !ready(ctx)) {
            Prompt p = promptOf();
            // Options typed with the name: run once they are in when what the command needs is ready, or will be
            // with them (SnapLoopToCurve's Curve=).
            p.enterAfterOptions = ctx.optionsWaiting ? readyGivenOptions(ctx) : ready(ctx);
            return cont(p);
        }
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) take(in.text);
        if (in.kind == Input::Kind::Curve && in.object) m_opt["curve"] = std::to_string(in.object);
        return cont(promptOf());
    }

protected:
    std::map<std::string, std::string> m_opt;
    virtual Step run(CommandContext& ctx) = 0;
    virtual bool ready(const CommandContext&) const { return true; }
    virtual bool readyGivenOptions(const CommandContext& ctx) const { return ready(ctx); }
    virtual void fillPrompt(Prompt& p) const = 0;
    Prompt promptOf() const
    {
        Prompt p;
        fillPrompt(p);
        return p;
    }
    std::string opt(const char* name, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(name));
        return it == m_opt.end() ? fallback : it->second;
    }
    bool has(const char* name) const { return m_opt.count(lower(name)) != 0; }
    double numberOpt(const char* name, double fallback) const
    {
        if (!has(name)) return fallback;
        const auto v = parseNumber(opt(name));
        return v ? *v : fallback;
    }
    void take(const std::string& text)
    {
        std::istringstream in(text);
        std::string w;
        while (in >> w) {
            const size_t eq = w.find('=');
            if (eq != std::string::npos && eq > 0) m_opt[lower(w.substr(0, eq))] = w.substr(eq + 1);
            else if (!w.empty()) m_opt[lower(w)] = "Yes";
        }
    }
};

// ---------------------------------------------------------------- ExtractFeatureLines (FIT-A)

class ExtractFeatureLinesCommand : public OptionCommand {
public:
    const char* name() const override { return "ExtractFeatureLines"; }

protected:
    void fillPrompt(Prompt& p) const override
    {
        p.text = "Press Enter to find the feature lines of the selected meshes (or Id=; none selected: the references)";
        p.options = {{"Angle", opt("angle", "30")},          {"Contrast", opt("contrast", "2")},   {"Ridges", opt("ridges", "Yes")},
                     {"RidgeAngle", opt("ridgeangle", "12")}, {"Turn", opt("turn", "50")},          {"MinLength", opt("minlength", "Auto")},
                     {"Smooth", opt("smooth", "4")},          {"Symmetry", opt("symmetry", "No")},  {"Output", opt("output", "Curves")},
                     {"Id", opt("id")}};
    }
    Step run(CommandContext& ctx) override
    {
        std::vector<ObjectId> ids;
        for (const char* k : {"id", "ids"})
            if (has(k))
                for (int i : intList(opt(k))) ids.push_back(ObjectId(i));
        if (ids.empty()) ids = ctx.doc.selected();
        if (ids.empty())
            for (const Object& o : ctx.doc.objects())
                if (o.reference && o.geometry && ON_Mesh::Cast(o.geometry.get())) ids.push_back(o.id);
        if (ids.empty()) return refuse("ExtractFeatureLines: select a mesh (or a SubD or surface), give Id=5, or mark the reference with SetReference.");
        FeatureLineSettings s;
        s.angle = std::clamp(numberOpt("angle", 30), 1.0, 179.0);
        s.contrast = std::max(0.0, numberOpt("contrast", 2));
        s.ridges = !has("ridges") || yes(opt("ridges"));
        s.ridgeAngle = std::clamp(numberOpt("ridgeangle", 12), 0.5, 179.0);
        s.turn = std::clamp(numberOpt("turn", 50), 1.0, 179.0);
        s.minLength = std::max(0.0, numberOpt("minlength", 0));
        s.smooth = std::clamp(int(numberOpt("smooth", 4)), 0, 50);
        s.gap = std::max(0.0, numberOpt("gap", 0));
        s.fitTolerance = std::max(0.0, numberOpt("tolerance", 0));
        // Symmetry=Y (the world plane y = 0) or Symmetry=y5 / Y=5: the plane y = 5.
        if (has("symmetry")) {
            std::string v = lower(opt("symmetry"));
            if (!v.empty() && v != "no" && v != "none" && v != "off") {
                const int axis = v[0] - 'x';
                if (axis < 0 || axis > 2) return refuse("ExtractFeatureLines: Symmetry is X, Y or Z (the world plane through 0; Symmetry=y500 for y = 500), or No.");
                s.symmetryAxis = axis;
                std::string rest = v.substr(1);
                if (!rest.empty() && rest[0] == '=') rest = rest.substr(1);
                if (!rest.empty())
                    if (const auto at = parseNumber(rest)) s.symmetryAt = *at;
            }
        }
        const std::string output = lower(opt("output", "curves"));
        const bool report = output.rfind("rep", 0) == 0, polylines = output.rfind("poly", 0) == 0;
        // Card LIKE-G (docs/commands/likeness.md): Output=Turns: where the form turns, each measured across (its angle and
        // radius), the lines of one round merged, as polylines turn.1 ... ranked by sharpness.
        if (output.rfind("turn", 0) == 0) {
            const TriSoup soup = triSoupOf(ctx.doc, ids);
            const std::vector<TurnInfo> turns = findTurns(soup, 20);
            std::string t;
            std::vector<ObjectId> madeTurns;
            for (const TurnInfo& T : turns) {
                ON_Polyline pl;
                for (const auto& q : T.points) pl.Append(q);
                ObjectId cid = 0;
                if (pl.Count() >= 2 && (cid = ctx.doc.add(ON_PolylineCurve(pl)))) {
                    madeTurns.push_back(cid);
                    ctx.doc.setObjectName(cid, T.name);
                    ctx.doc.setObjectColor(cid, ON_Color(26, 138, 58));
                }
                t += "\n  " + (cid ? "id " + std::to_string(cid) + " " : std::string()) + T.name + ": " + T.kind + ", turns " + num(T.angle) + " deg, radius " +
                     (T.radius > 0 ? num(T.radius) : std::string("0 (a crease)")) + ", length " + num(T.length) + ", middle " + pt(T.centre) +
                     ", clearest in the " + T.view + " view (x along the length)";
            }
            if (!madeTurns.empty()) ctx.doc.setSelection(madeTurns);
            return done("ExtractFeatureLines Output=Turns: " + std::to_string(turns.size()) + " turn(s), sharpest first" + t +
                        (turns.empty() ? std::string("") : "\nNamed turn.<n> (green). Place ours' creases or tight loop pairs on them first; check likeness turns=true compares."));
        }
        std::string text;
        std::vector<ObjectId> made;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) return refuse("No object with id " + std::to_string(id) + ".");
            const ON_Mesh m = ON_Mesh::Cast(o->geometry.get()) ? *ON_Mesh::Cast(o->geometry.get()) : meshForRemesh(*o->geometry);
            if (m.FaceCount() == 0) {
                text += "\nObject " + std::to_string(id) + ": no faces to read.";
                continue;
            }
            const FeatureLineResult r = extractFeatureLines(m, s);
            const double tol = s.fitTolerance > 0 ? s.fitTolerance : 0.002 * r.diagonal;
            text += "\nObject " + std::to_string(id) + ": " + std::to_string(r.lines.size()) + " feature lines from " + std::to_string(r.candidateEdges) + " of " +
                    std::to_string(r.meshEdges) + " edges (median turn " + num(r.medianTurn) + " deg; " + std::to_string(r.joined) + " joined across gaps, " +
                    std::to_string(r.droppedShort) + " short ones dropped" +
                    (s.symmetryAxis >= 0 ? ", mirrored about " + std::string(1, char('x' + s.symmetryAxis)) + " = " + num(s.symmetryAt) + " (" +
                                               std::to_string(r.mergedMirror) + " found on both sides merged)"
                                         : std::string()) +
                    ")." + (r.lines.empty() ? " " + r.why : std::string());
            int n = 0;
            std::map<FeatureKind, int> counter;
            for (const FeatureLine& L : r.lines) {
                const int k = ++counter[L.kind];
                std::string label = std::string("feature.") + featureKindName(L.kind) + "." + std::to_string(k);
                ObjectId cid = 0;
                if (!report) {
                    std::unique_ptr<ON_Curve> c;
                    if (polylines) {
                        ON_Polyline pl;
                        for (const auto& q : L.points) pl.Append(q);
                        if (L.closed && !L.points.empty()) pl.Append(L.points.front());
                        if (pl.Count() >= 2) c = std::make_unique<ON_PolylineCurve>(pl);
                    } else {
                        c = featureCurve(L, tol);
                    }
                    if (c && (cid = ctx.doc.add(*c))) {
                        made.push_back(cid);
                        ctx.doc.setObjectName(cid, label);
                        ctx.doc.setObjectColor(cid, L.kind == FeatureKind::Sharp    ? ON_Color(220, 40, 40)
                                                    : L.kind == FeatureKind::Ridge ? ON_Color(235, 140, 20)
                                                                                   : ON_Color(40, 110, 220));
                    }
                }
                if (++n <= 40)
                    text += "\n  " + (cid ? "id " + std::to_string(cid) + " " : std::string()) + label + ": " + featureKindName(L.kind) + (L.closed ? ", closed" : "") +
                            ", length " + num(L.length) + ", mean turn " + num(L.meanAngle) + " deg, " +
                            (L.closed ? "through " + pt(L.points.front()) : "from " + pt(L.points.front()) + " to " + pt(L.points.back())) +
                            (L.onPlane ? " (on the mirror plane)" : L.mirrored ? " (mirror image)" : "");
            }
            if (n > 40) text += "\n  ... " + std::to_string(n - 40) + " shorter lines not listed";
        }
        if (!made.empty()) ctx.doc.setSelection(made);
        return done("ExtractFeatureLines:" + text +
                    (made.empty() ? std::string()
                                  : "\nMade " + std::to_string(made.size()) +
                                        " curves (selected; red sharp, orange ridge, blue valley; named feature.<kind>.<n>). Lay main SubD loops "
                                        "along them, then SnapLoopToCurve Curve=<id> Crease=Yes."));
    }
};

// ---------------------------------------------------------------- SnapLoopToCurve (FIT-B)

// The picked edges in order: one chain (open or closed) of net points. False when they branch or fall apart.
bool chainOfEdges(const std::vector<std::pair<int, int>>& edges, std::vector<int>& chain, bool& closed)
{
    std::map<int, std::vector<int>> nb;
    for (const auto& [a, b] : edges) nb[a].push_back(b), nb[b].push_back(a);
    for (const auto& [v, l] : nb)
        if (l.size() > 2) return false;
    int start = nb.begin()->first;
    closed = true;
    for (const auto& [v, l] : nb)
        if (l.size() == 1) {
            start = v, closed = false;
            break;
        }
    chain = {start};
    int prev = -1, cur = start;
    while (true) {
        int next = -1;
        for (int w : nb[cur])
            if (w != prev && (chain.size() < 2 || w != chain[chain.size() - 2])) {
                next = w;
                break;
            }
        if (next < 0 || next == start) break;
        chain.push_back(next);
        prev = cur, cur = next;
    }
    return chain.size() == nb.size();
}

class SnapLoopToCurveCommand : public OptionCommand {
public:
    const char* name() const override { return "SnapLoopToCurve"; }

protected:
    bool ready(const CommandContext& ctx) const override { return !partsByObject(ctx.doc, SubDPickEdges).empty() && curveId(ctx); }
    bool readyGivenOptions(const CommandContext& ctx) const override { return !partsByObject(ctx.doc, SubDPickEdges).empty(); }
    ObjectId curveId(const CommandContext& ctx) const
    {
        if (has("curve")) {
            const auto v = intList(opt("curve"));
            return v.empty() ? 0 : ObjectId(v[0]);
        }
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) return id;
        return 0;
    }
    void fillPrompt(Prompt& p) const override
    {
        p.text = "Pick a SubD edge loop or run (Cmd+Shift, or select_parts) and the curve to lay it on (Curve=id), then Enter";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        p.subdParts = SubDPickEdges;
        p.options = {{"Curve", opt("curve", "Pick")},
                     {"Crease", opt("crease", "Yes")},
                     {"Spacing", opt("spacing", "Keep")},
                     {"Carry", opt("carry", "0.5")}};
    }
    Step run(CommandContext& ctx) override
    {
        const ObjectId cid = curveId(ctx);
        const Object* co = cid ? ctx.doc.find(cid) : nullptr;
        const ON_Curve* curve = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
        if (!curve) return refuse("SnapLoopToCurve: give the curve (Curve=12: ExtractFeatureLines' ids), or select it with the picked edges.");
        const auto byObject = partsByObject(ctx.doc, SubDPickEdges);
        if (byObject.empty()) return refuse("SnapLoopToCurve: pick the SubD edges first (select_parts kind=edge, a loop: loop=true).");
        const bool crease = !has("crease") || yes(opt("crease"));
        const bool even = lower(opt("spacing", "keep")).rfind("even", 0) == 0;
        const double carry = std::clamp(numberOpt("carry", 0.5), 0.0, 1.0);
        // The curve as a fine run of points with their parameters and lengths along it.
        const ON_Interval dom = curve->Domain();
        const int N = 2000;
        std::vector<ON_3dPoint> cp(N + 1);
        std::vector<double> cs(N + 1, 0), ct(N + 1);
        for (int i = 0; i <= N; ++i) {
            ct[size_t(i)] = dom.ParameterAt(double(i) / N);
            cp[size_t(i)] = curve->PointAt(ct[size_t(i)]);
            if (i) cs[size_t(i)] = cs[size_t(i - 1)] + cp[size_t(i)].DistanceTo(cp[size_t(i - 1)]);
        }
        const double CL = cs[N];
        const bool curveClosed = curve->IsClosed();
        auto nearestS = [&](const ON_3dPoint& p) {
            double best = 1e300, s = 0;
            for (int i = 0; i < N; ++i) {
                const ON_3dVector d = cp[size_t(i + 1)] - cp[size_t(i)];
                const double l2 = d * d;
                const double u = l2 > 0 ? std::clamp(((p - cp[size_t(i)]) * d) / l2, 0.0, 1.0) : 0.0;
                const double e = p.DistanceTo(cp[size_t(i)] + u * d);
                if (e < best) best = e, s = cs[size_t(i)] + u * (cs[size_t(i + 1)] - cs[size_t(i)]);
            }
            return s;
        };
        auto pointAtS = [&](double s) {
            if (curveClosed) s = std::fmod(std::fmod(s, CL) + CL, CL);
            s = std::clamp(s, 0.0, CL);
            const size_t j = size_t(std::max<long>(1, std::lower_bound(cs.begin(), cs.end(), s) - cs.begin()));
            const size_t i = std::min<size_t>(j, size_t(N));
            const double seg = cs[i] - cs[i - 1];
            const double u = seg > 0 ? (s - cs[i - 1]) / seg : 0;
            return curve->PointAt(ct[i - 1] + u * (ct[i] - ct[i - 1]));
        };
        std::string text, why;
        int changed = 0;
        std::vector<SubDPart> after;
        for (const auto& [id, parts] : byObject) {
            const Object* o = ctx.doc.find(id);
            const ON_SubD* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            SubDNet net = subdNet(*s);
            const NetParts np = netParts(*s, parts);
            std::vector<int> chain;
            bool closed = false;
            if (np.edges.empty() || !chainOfEdges(np.edges, chain, closed)) {
                why = "the picked edges of SubD " + std::to_string(id) + " are not one loop or run (they branch or fall apart)";
                continue;
            }
            if (closed && !curveClosed) {
                why = "a closed loop needs a closed curve";
                continue;
            }
            // Fractions along the chain (by its length, or even).
            const size_t n = chain.size();
            std::vector<double> f(n, 0);
            double total = 0;
            for (size_t i = 1; i < n; ++i) f[i] = f[i - 1] + (even ? 1.0 : net.pts[size_t(chain[i])].DistanceTo(net.pts[size_t(chain[i - 1])]));
            total = f[n - 1] + (closed ? (even ? 1.0 : net.pts[size_t(chain[n - 1])].DistanceTo(net.pts[size_t(chain[0])])) : 0.0);
            if (!(total > 0)) continue;
            for (double& x : f) x /= total;
            // Where on the curve it runs: from the first point's nearest place to the last's (or once round).
            const double s0 = nearestS(net.pts[size_t(chain[0])]);
            double span = 0;
            if (closed) {
                const double s1 = nearestS(net.pts[size_t(chain[1])]);
                double fwd = std::fmod(s1 - s0 + CL, CL);
                span = fwd < CL / 2 ? CL : -CL;
            } else {
                const double s1 = nearestS(net.pts[size_t(chain[n - 1])]);
                span = s1 - s0;
                if (curveClosed) {
                    // The way round that passes the chain's middle.
                    const double alt = span > 0 ? span - CL : span + CL;
                    const ON_3dPoint mid = net.pts[size_t(chain[n / 2])];
                    if (pointAtS(s0 + f[n / 2] * alt).DistanceTo(mid) < pointAtS(s0 + f[n / 2] * span).DistanceTo(mid)) span = alt;
                }
            }
            std::vector<ON_3dPoint> target(n);
            for (size_t i = 0; i < n; ++i) target[i] = pointAtS(s0 + f[i] * span);
            // The curve's kinks (a joined outline's corners, ExtractFeatureLines' kinks): the nearest chain point goes
            // exactly onto each and is made a corner, so the crease turns there sharply instead of rounding it.
            int corners = 0;
            {
                std::vector<double> kinkT;
                double t = dom[0];
                for (int guard = 0; guard < 1000; ++guard) {
                    int hint = 0;
                    if (!curve->GetNextDiscontinuity(ON::continuity::G1_continuous, t, dom[1], &t, &hint, nullptr, std::cos(10.0 * ON_PI / 180.0)))
                        break;
                    kinkT.push_back(t);
                }
                if (curveClosed && curve->IsClosed()) {  // the seam: a kink when its two sides' tangents differ
                    const ON_3dVector a = curve->TangentAt(dom[0]), b = curve->TangentAt(dom[1]);
                    if (a * b < std::cos(10.0 * ON_PI / 180.0)) kinkT.push_back(dom[0]);
                }
                // Each kink to the chain point nearest it in space (not an open chain's ends); then the points between
                // two such anchors spread along the curve between them, so none crosses a kink.
                std::vector<char> used(n, 0);
                std::vector<std::pair<double, double>> anchors;  // (place along the chain 0..1, place along the curve)
                auto unwrap = [&](double sk) {
                    if (!curveClosed) return sk;
                    double d = std::fmod(sk - s0, CL);
                    if (d < 0) d += CL;
                    if (span < 0 && d > 0) d -= CL;
                    return s0 + d;
                };
                std::vector<std::pair<size_t, ON_3dPoint>> placed;
                for (double kt : kinkT) {
                    const ON_3dPoint K = curve->PointAt(kt);
                    size_t best = n;
                    double bd = 1e300;
                    for (size_t i = 0; i < n; ++i) {
                        if (used[i] || (!closed && (i == 0 || i + 1 == n))) continue;
                        if (const double d = net.pts[size_t(chain[i])].DistanceTo(K); d < bd) bd = d, best = i;
                    }
                    if (best == n) continue;
                    used[best] = 1;
                    placed.push_back({best, K});
                    anchors.push_back({f[best], unwrap(nearestS(K))});
                }
                if (!anchors.empty()) {
                    anchors.push_back({0.0, s0});
                    anchors.push_back({1.0, s0 + span});
                    std::sort(anchors.begin(), anchors.end());
                    // Anchors out of order along the curve (a kink given to a point past another): the later dropped.
                    std::vector<std::pair<double, double>> ok;
                    for (const auto& A : anchors)
                        if (ok.empty() || (span >= 0 ? A.second >= ok.back().second : A.second <= ok.back().second)) ok.push_back(A);
                    for (size_t i = 0; i < n; ++i) {
                        const double u = f[i];
                        size_t k = 0;
                        while (k + 2 < ok.size() && ok[k + 1].first <= u) ++k;
                        const auto& A = ok[k];
                        const auto& B = ok[std::min(k + 1, ok.size() - 1)];
                        const double w = B.first > A.first ? (u - A.first) / (B.first - A.first) : 0;
                        target[i] = pointAtS(A.second + w * (B.second - A.second));
                    }
                    for (const auto& [i, K] : placed) {
                        bool inOrder = false;
                        for (const auto& A : ok) inOrder = inOrder || std::abs(A.first - f[i]) < 1e-12;
                        if (!inOrder) continue;
                        target[i] = K;
                        if (crease) net.corners.insert(chain[i]);
                        ++corners;
                    }
                }
            }
            if (crease)
                for (size_t i = 0; i + 1 < n + (closed ? 1 : 0); ++i) {
                    const int a = chain[i], b = chain[(i + 1) % n];
                    if (net.facesOf(a, b).size() == 2) net.creases.insert(SubDNet::key(a, b));
                }
            const std::vector<ON_3dPoint> before = net.pts;
            // The chain's points moved until their smooth-surface points lie on the curve.
            std::string invalid;
            auto settle = [&](int rounds) {
                double worst = 0;
                for (int r = 0; r < rounds; ++r) {
                    std::string w;
                    const auto sub = subdOfNet(net, s, &w);
                    if (!sub) {
                        invalid = w;
                        return -1.0;
                    }
                    worst = 0;
                    for (size_t i = 0; i < n; ++i) {
                        const ON_SubDVertex* v = sub->VertexFromId(unsigned(chain[i] + 1));
                        if (!v) continue;
                        const ON_3dPoint L = v->SurfacePoint();
                        worst = std::max(worst, L.DistanceTo(target[i]));
                        net.pts[size_t(chain[i])] += target[i] - L;
                    }
                    if (worst < 1e-6) break;
                }
                return worst;
            };
            for (size_t i = 0; i < n; ++i) net.pts[size_t(chain[i])] = target[i];
            double worst = settle(10);
            if (carry > 0 && worst >= 0) {
                // The ring of points next to the chain moved part of the way with it, so the faces there do not fold.
                std::set<int> onChain(chain.begin(), chain.end());
                std::map<int, std::pair<ON_3dVector, int>> pull;
                for (const auto& [e, cnt] : net.edges()) {
                    const bool ia = onChain.count(e.first), ib = onChain.count(e.second);
                    if (ia == ib) continue;
                    const int c = ia ? e.first : e.second, o2 = ia ? e.second : e.first;
                    auto& [d, k] = pull[o2];
                    d += net.pts[size_t(c)] - before[size_t(c)], ++k;
                }
                for (const auto& [v, dk] : pull) net.pts[size_t(v)] += carry * dk.first / double(dk.second);
                worst = settle(6);
            }
            if (worst < 0) {
                why = "the moved net is not a valid SubD" + (invalid.empty() ? std::string() : " (" + invalid + ")");
                continue;
            }
            std::string w;
            const ON_SubD* made = nullptr;
            if (!replaceWithNet(ctx.doc, id, net, w, &made)) {
                why = w;
                continue;
            }
            ++changed;
            std::vector<std::pair<int, int>> chainEdges;
            for (size_t i = 0; i + 1 < n + (closed ? 1 : 0); ++i) chainEdges.push_back({chain[i], chain[(i + 1) % n]});
            for (const SubDPart& p : partsFromNet(*made, id, {}, chainEdges)) after.push_back(p);
            text += " SubD " + std::to_string(id) + ": " + std::to_string(n) + (closed ? " points round a loop" : " points along a run") +
                    " laid on curve " + std::to_string(cid) + " (its smooth surface within " + num(worst) + " of it)" +
                    (corners ? ", " + std::to_string(corners) + " of them on the curve's kinks (made corners)" : std::string()) +
                    (crease ? ", creased" : "") + ".";
        }
        ctx.doc.clearPointSelection();
        ctx.doc.setSubDParts(after);
        if (!changed) return refuse("SnapLoopToCurve: nothing changed" + (why.empty() ? std::string(".") : ": " + why + "."));
        return done("SnapLoopToCurve:" + text + " The edges stay picked. ProjectToTarget keeps creased edges where they are (KeepCreases=Yes) and "
                    "Hold=" + std::to_string(cid) + " keeps points on this curve.");
    }
};

// ---------------------------------------------------------------- DeviationMap (FIT-C)

class DeviationMapCommand : public OptionCommand {
public:
    const char* name() const override { return "DeviationMap"; }

protected:
    void fillPrompt(Prompt& p) const override
    {
        p.text = "Press Enter to colour the selected model (or Id=) by its distance to the reference (Against=, or the references)";
        p.options = {{"Id", opt("id")},           {"Against", opt("against", "References")}, {"Half", opt("half", "No")},
                     {"Top", opt("top", "Auto")}, {"Bands", opt("bands", "5")}};
    }
    Step run(CommandContext& ctx) override
    {
        FitDeviationRequest fr;
        for (const char* k : {"id", "ids"})
            if (has(k))
                for (int i : intList(opt(k))) fr.ours.push_back(ObjectId(i));
        if (fr.ours.empty())
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && !o->reference && o->geometry &&
                                                        (ON_SubD::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()) ||
                                                         ON_Brep::Cast(o->geometry.get()) || ON_Extrusion::Cast(o->geometry.get())))
                    fr.ours.push_back(id);
        if (fr.ours.empty()) return refuse("DeviationMap: select the model (a SubD, mesh or polysurface) or give Id=.");
        if (has("against") && lower(opt("against")) != "references")
            for (int i : intList(opt("against"))) fr.reference.push_back(ObjectId(i));
        if (fr.reference.empty())
            for (const Object& o : ctx.doc.objects())
                if (o.reference && std::find(fr.ours.begin(), fr.ours.end(), o.id) == fr.ours.end()) fr.reference.push_back(o.id);
        if (fr.reference.empty()) return refuse("DeviationMap: give Against=5 (the reference), or mark it with SetReference.");
        for (ObjectId id : fr.ours)
            if (!ctx.doc.find(id)) return refuse("No object with id " + std::to_string(id) + ".");
        for (ObjectId id : fr.reference)
            if (!ctx.doc.find(id)) return refuse("No object with id " + std::to_string(id) + " in Against.");
        if (has("half")) {
            std::string h = lower(opt("half"));
            if (!h.empty() && h != "no" && h != "none") {
                if (h[0] == '+') fr.halfSide = 1, h = h.substr(1);
                else if (h[0] == '-') fr.halfSide = -1, h = h.substr(1);
                fr.halfAxis = h.empty() ? -1 : h[0] - 'x';
                if (fr.halfAxis < 0 || fr.halfAxis > 2) return refuse("DeviationMap: Half is X, Y or Z (+y / -y: the side kept), or No.");
                fr.halfAt = numberOpt("halfat", 0);
            }
        }
        std::string text;
        const auto made = addDeviationMap(ctx.doc, fr, numberOpt("top", 0), int(numberOpt("bands", 5)), &text);
        if (made.empty()) return refuse("DeviationMap: " + text);
        // Measured without the bands just made.
        const FitDeviationResult fd = measureFitDeviation(ctx.doc, fr);
        std::string numbers;
        if (fd.to.all.done)
            numbers = " Model to reference: mean " + num(fd.to.all.mean) + ", p95 " + num(fd.to.all.p95) + ", max " + num(fd.to.all.max) + " at " +
                      pt(fd.to.all.maxAt) + ".";
        if (fd.from.all.done)
            numbers += " Reference to model: mean " + num(fd.from.all.mean) + ", p95 " + num(fd.from.all.p95) + ", max " + num(fd.from.all.max) + ".";
        return done("DeviationMap: " + text + "." + numbers + (fd.half.empty() ? "" : " Only " + fd.half + ".") +
                    " The bands are not part of the model: delete them when done (SelName deviation*, Delete).");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ExtractFeatureLines", dn::ExtractFeatureLinesCommand())
DN_COMMAND("SnapLoopToCurve", dn::SnapLoopToCurveCommand())
DN_COMMAND("DeviationMap", dn::DeviationMapCommand())

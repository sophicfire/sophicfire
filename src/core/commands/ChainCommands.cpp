// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F"): Chain and Clasp.
//   Chain Type=Cable Width=2 Length=450 Clasp=Lobster   links along a picked curve (or laid as a necklace loop, or hung
//                                                       between two points with Hang=Yes), the count from the length,
//                                                       a closed chain evened out to meet or bridged by its clasp
//   Clasp Type=Lobster State=Open                       a clasp on a chain's ends, in place of a piece's clasp, hung
//                                                       from a ring (a pendant's bail), or on its own
// Both take Scale= like card 66S's tools: the scale gives the defaults (core/ChainPieces.h), never the method.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

#include "core/ChainPieces.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/PointInput.h"
#include "core/ScaleTools.h"
#include "core/Scales.h"
#include "core/Units.h"
#include "core/commands/Jewel66fCommand.h"

namespace dn::jewel66f {
namespace {

namespace st = dn::scaletools;
namespace jn = dn::jewelnodes;
namespace cp = dn::chainpieces;
namespace cl = dn::clasps;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

double tolOf(const Document& doc) { return std::max(doc.absoluteTolerance(), 1e-9); }
std::string u(const Document& doc) { return unitsShort(doc.units()); }

std::string vtext(const ON_3dPoint& p) { return st::numText(p.x, 6) + "," + st::numText(p.y, 6) + "," + st::numText(p.z, 6); }
std::string vtext(const ON_3dVector& p) { return st::numText(p.x, 6) + "," + st::numText(p.y, 6) + "," + st::numText(p.z, 6); }
bool readV(const std::string& t, double v[3])
{
    return std::sscanf(t.c_str(), "%lf,%lf,%lf", &v[0], &v[1], &v[2]) == 3;
}

std::string stringOf(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

void groupThem(Document& doc, const std::vector<ObjectId>& ids)
{
    if (ids.size() < 2) return;
    GroupRef g;
    g.id = doc.newGroupId();
    g.name = doc.newGroupName();
    for (ObjectId id : ids) {
        auto groups = doc.find(id) ? doc.find(id)->groups : std::vector<GroupRef>{};
        groups.push_back(g);
        doc.setGroups(id, groups);
    }
}

// Parts with the same role joined into one object each ("Chain / cable / link"): a long chain is one object, not
// hundreds.
std::vector<ObjectId> addParts(Document& doc, std::vector<cp::BuiltPart>& parts, const std::string& prefix,
                               const std::vector<std::pair<std::string, std::string>>& extra = {})
{
    std::vector<std::string> order;
    std::map<std::string, std::unique_ptr<ON_Brep>> byRole;
    for (auto& p : parts) {
        if (!p.brep) continue;
        auto& b = byRole[p.role];
        if (!b) {
            order.push_back(p.role);
            b = std::move(p.brep);
        } else {
            b->Append(*p.brep);
        }
    }
    std::vector<ObjectId> ids;
    for (const auto& role : order) {
        const ObjectId id = doc.add(*byRole[role]);
        if (!id) continue;
        doc.setObjectName(id, prefix + " / " + role);
        std::vector<std::pair<std::string, std::string>> us = {{jewelry::fit::kRoleKey, role == "link" ? "chain" : role == "cap" ? "chain" : "clasp"}};
        if (role == "link")
            for (const auto& e : extra) us.push_back(e);
        doc.setObjectUserStrings(id, std::move(us));
        ids.push_back(id);
    }
    return ids;
}

// ================================================================ Chain

std::string& chainScale()
{
    static std::string s = "Auto";
    return s;
}

class ChainCommand : public Command66F {
public:
    ChainCommand()
    {
        addNum("Width", "Chain width (across a link's outside)", 0, true);
        addNum("Wire", "Wire thickness", 0, true);
        addNum("Length", "The chain's length, its clasp included", 0, true);
        addNum("Sag", "How far a hung chain sags, as a share of the span", 0, true);
        addWord("Type", jn::linkKindNames(), "Cable");
        std::vector<std::string> claspWords{"Auto"};
        for (const auto& c : cp::claspChoices()) claspWords.push_back(c);
        addWord("Clasp", claspWords, "Auto");
        addWord("State", {"Closed", "Open"}, "Closed");
        addWord("Hang", {"No", "Yes"}, "No");
    }
    const char* name() const override { return "Chain"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        readLine(args);
        if (word("Hang") == "Yes") return m_stage = Stage::HangA, cont(prompt(), m_why);
        for (ObjectId id : st::selectedWhere(ctx.doc, [](const Object& o) { return ON_Curve::Cast(o.geometry.get()) != nullptr; }))
            if (!m_curve) m_curve = id;
        // Options typed with the name come at the first prompt: wait for them, then the runner presses Enter.
        if (m_curve && ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, m_why);
        }
        if (m_curve) return make(ctx);
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (freeAnswer(in)) return cont(prompt());
        Step st;
        if (common(in, st, [this] { return prompt(); })) {
            if (m_stage == Stage::Curve && word("Hang") == "Yes") m_stage = Stage::HangA, st.prompt = prompt();
            return st;
        }
        if (m_stage == Stage::Curve) {
            if (in.kind == Input::Kind::Curve && in.object) {
                m_curve = in.object;
                return make(ctx);
            }
            if (in.kind == Input::Kind::Enter) {
                if (word("Hang") == "Yes" && !m_curve) return m_stage = Stage::HangA, cont(prompt());
                for (ObjectId id : st::selectedWhere(ctx.doc, [](const Object& o) { return ON_Curve::Cast(o.geometry.get()) != nullptr; }))
                    if (!m_curve) m_curve = id;
                return make(ctx);
            }
            return cont(prompt());
        }
        ON_3dPoint p = ON_3dPoint::UnsetPoint;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text)
            if (const auto q = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) p = *q;
        if (!p.IsValid()) return cont(prompt());
        if (m_stage == Stage::HangA) return m_a = p, m_stage = Stage::HangB, cont(prompt());
        m_b = p;
        return make(ctx);
    }

private:
    enum class Stage { Curve, HangA, HangB };
    Stage m_stage = Stage::Curve;
    ObjectId m_curve = 0;
    ON_3dPoint m_a, m_b;

    std::string& scaleSetting() const override { return chainScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        if (m_stage == Stage::Curve) {
            p.text = "Pick the curve the chain follows (Enter: a necklace loop on the construction plane)";
            p.pickCurve = true;
        } else {
            p.text = m_stage == Stage::HangA ? "Where the chain hangs from" : "Where it hangs to";
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        const double tol = tolOf(doc);
        std::unique_ptr<ON_Curve> own;
        const ON_Curve* path = nullptr;
        double diag = 0;
        if (m_curve) {
            const Object* o = doc.find(m_curve);
            path = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!path) return cancelled("The curve is gone.");
            diag = path->BoundingBox().Diagonal().Length();
        } else if (m_stage == Stage::HangB) {
            diag = m_a.DistanceTo(m_b);
        } else if (given("Length")) {
            diag = num("Length", 0) / ON_PI;
        }
        bool guessed = false;
        const scales::Scale& sc = st::resolveScale(scaleSetting(), diag, doc.units(), &guessed);
        const double k = scales::toModel(sc, doc);
        const cp::Defaults d = cp::defaultsFor(sc, k);
        cp::ChainBuild b;
        b.kind = jn::linkKindNamed(word("Type")).value_or(jn::LinkKind::Cable);
        b.width = num("Width", d.chainWidth);
        b.wire = num("Wire", 0);
        b.open = word("State") == "Open";
        b.minWall = std::max(sc.minWall, 1e-9) * k;
        b.tol = tol;
        std::string clasp = word("Clasp");
        const bool hang = m_stage == Stage::HangB;
        if (clasp == "Auto") clasp = hang ? "None" : d.clasp;
        if (clasp != "None") b.clasp = cl::claspKindNamed(clasp);
        std::string note;
        if (hang) {
            // A catenary between the two points: as long as asked, else sagging Sag of the span (a gentle 6 %).
            const double span = m_a.DistanceTo(m_b);
            if (!(span > 0)) return cancelled("The two points are the same.");
            const double sag = num("Sag", 0.06);
            const double L = given("Length") ? std::max(num("Length", 0), span * 1.0005) : span * (1 + 8.0 / 3.0 * sag * sag);
            own = jn::catenary(m_a, m_b, L, -ctx.cplane.zaxis);
            if (!own) return cancelled("The hanging curve could not be made.");
            path = own.get();
            b.length = 0;
        } else if (!path) {
            own = cp::necklaceLoop(num("Length", d.chainLength), ctx.cplane);
            if (!own) return cancelled("The loop could not be made.");
            path = own.get();
        } else if (!path->IsClosed()) {
            b.length = num("Length", 0);
        } else if (given("Length")) {
            note = " (the closed curve sets the length)";
        }
        const ON_3dVector up = ctx.cplane.zaxis;
        cp::ChainBuilt built = cp::buildChain(*path, b, path->IsPlanar() ? nullptr : &up);
        if (!built.why.empty() || built.parts.empty()) return cancelled(built.why.empty() ? "No chain could be made." : built.why);
        const std::string un = " " + u(doc);
        const std::string kind = word("Type");
        std::vector<std::pair<std::string, std::string>> extra = {{"Chain.Type", kind}, {"Chain.Width", st::numText(built.width)}, {"Chain.Wire", st::numText(built.wire)},
                                                                  {"Chain.Clasp", b.clasp ? clasp : "None"}};
        auto ids = addParts(doc, built.parts, "Chain / " + kind, extra);
        if (built.freeEnds && !ids.empty()) {
            // The free ends, for a clasp put on later (Clasp with this chain selected).
            auto us = doc.find(ids[0])->userStrings;
            for (int e = 0; e < 2; ++e) us.push_back({"Chain.End" + std::to_string(e), vtext(built.hook[e]) + ";" + vtext(built.out[e]) + ";" + vtext(built.across[e])});
            doc.setObjectUserStrings(ids[0], std::move(us));
        }
        groupThem(doc, ids);
        doc.setSelection(ids);
        std::ostringstream o;
        o << kind << " chain " << st::numText(built.width, 3) << un << " wide (" << st::numText(built.wire, 3) << un << " wire), "
          << st::numText(built.length, 2) << un << (built.closed ? (b.clasp ? " round, clasp included" : " round, endless") : " long") << note << ": " << built.links << " links, "
          << st::numText(built.pitch, 3) << un << " apart.";
        if (b.clasp) {
            o << " " << built.claspSizes << ".";
            for (const auto& c : built.claspChecks) o << " " << char(std::toupper(c[0])) << c.substr(1) << ".";
        }
        if (built.clashes.empty()) o << " No links run into each other (pulled taut it bends round " << st::numText(built.minBend, 3) << un << " at the least).";
        else o << " Tight bend: " << cp::clashText(built.clashes, built.minBend, u(doc)) << ".";
        o << " " << st::scaleWords(sc, guessed, diag, doc.units()) << ".";
        return done(o.str());
    }
};

// ================================================================ Clasp

std::string& claspScale()
{
    static std::string s = "Auto";
    return s;
}

// A ring-like part: its middle, its plane's normal, its centre line radius and wire (from its points' spread).
bool ringOf(const ON_Geometry& g, ON_3dPoint& c, ON_3dVector& n, double& R, double& wire)
{
    const auto pts = st::pointsOf(g, 1e-3 * (1 + g.BoundingBox().Diagonal().Length()), 4000);
    if (pts.size() < 12) return false;
    c = ON_3dPoint(0, 0, 0);
    for (const auto& p : pts) c += p;
    c = c / double(pts.size());
    double C[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    for (const auto& p : pts) {
        const double v[3] = {p.x - c.x, p.y - c.y, p.z - c.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) C[i][j] += v[i] * v[j];
    }
    // The least spread direction: power iteration on (trace I - C).
    const double tr = C[0][0] + C[1][1] + C[2][2];
    ON_3dVector x(0.3, 0.5, 0.8);
    for (int it = 0; it < 200; ++it) {
        ON_3dVector y(tr * x.x - (C[0][0] * x.x + C[0][1] * x.y + C[0][2] * x.z), tr * x.y - (C[1][0] * x.x + C[1][1] * x.y + C[1][2] * x.z),
                      tr * x.z - (C[2][0] * x.x + C[2][1] * x.y + C[2][2] * x.z));
        if (!y.Unitize()) break;
        x = y;
    }
    n = x;
    double outR = 0, lo = 1e300, hi = -1e300;
    for (const auto& p : pts) {
        const ON_3dVector v = p - c;
        const double h = v * n;
        outR = std::max(outR, (v - h * n).Length());
        lo = std::min(lo, h), hi = std::max(hi, h);
    }
    wire = hi - lo;
    R = outR - 0.5 * wire;
    return R > 0.5 * wire && wire > 0;
}

class ClaspCommand : public Command66F {
public:
    ClaspCommand()
    {
        addNum("Width", "The chain's width (sizes the clasp)", 0, true);
        addNum("Size", "The clasp's length (a ring's diameter)", 0, true);
        addWord("Type", cl::claspKindNames(), "Lobster");
        addWord("State", {"Closed", "Open"}, "Closed");
    }
    const char* name() const override { return "Clasp"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        readLine(args);
        for (ObjectId id : ctx.doc.selected())
            if (!m_target) m_target = id;
        if (m_target && ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, m_why);
        }
        if (m_target) return make(ctx);
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (freeAnswer(in)) return cont(prompt());
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind == Input::Kind::Enter) {
            for (ObjectId id : ctx.doc.selected())
                if (!m_target) m_target = id;
            return make(ctx);
        }
        return cont(prompt());
    }

private:
    ObjectId m_target = 0;
    std::string& scaleSetting() const override { return claspScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        p.text = "Select a chain, a piece's clasp or a ring to hang it from. Press Enter when done (nothing: a clasp on its own)";
        p.selectObjects = true;
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        const double tol = tolOf(doc);
        const Object* t = m_target ? doc.find(m_target) : nullptr;
        const double diag = t && t->geometry ? t->geometry->BoundingBox().Diagonal().Length() : 0;
        bool guessed = false;
        const scales::Scale& sc = st::resolveScale(scaleSetting(), diag, doc.units(), &guessed);
        const double k = scales::toModel(sc, doc);
        const cp::Defaults d = cp::defaultsFor(sc, k);
        cl::ClaspSet s;
        s.kind = cl::claspKindNamed(word("Type")).value_or(cl::ClaspKind::Lobster);
        s.open = word("State") == "Open";
        s.minWall = std::max(sc.minWall, 1e-9) * k;
        s.size = num("Size", 0);
        s.tol = tol;
        s.chainWidth = num("Width", d.chainWidth);
        std::string where;
        ON_Plane frameA = ctx.cplane, frameB;
        bool twoFrames = false;
        std::vector<ObjectId> removed;
        if (t) {
            const std::string ends0 = stringOf(*t, "Chain.End0"), ends1 = stringOf(*t, "Chain.End1");
            const std::string role = stringOf(*t, jewelry::fit::kRoleKey);
            if (!ends0.empty() && !ends1.empty()) {
                // A chain's free ends: the clasp at end 1, its mate at end 0.
                if (!given("Width")) {
                    const double w = std::atof(stringOf(*t, "Chain.Width").c_str());
                    if (w > 0) s.chainWidth = w;
                }
                const double wire = std::atof(stringOf(*t, "Chain.Wire").c_str());
                if (wire > 0) s.wire = wire;
                auto frameAt = [&](const std::string& text, bool mate, double L) {
                    double h[3], o[3], a[3];
                    std::string t2 = text;
                    for (char& ch : t2)
                        if (ch == ';') ch = ' ';
                    std::istringstream is(t2);
                    std::string p1, p2, p3;
                    is >> p1 >> p2 >> p3;
                    readV(p1, h), readV(p2, o), readV(p3, a);
                    ON_3dVector x(o[0], o[1], o[2]);
                    x.Unitize();
                    ON_3dPoint hook(h[0], h[1], h[2]);
                    if (mate) hook = hook + L * x, x = -x;
                    ON_3dVector z = ctx.cplane.zaxis - (ctx.cplane.zaxis * x) * x;
                    if (!z.Unitize()) z = ON_3dVector(a[0], a[1], a[2]);
                    return ON_Plane(hook, x, ON_CrossProduct(z, x));
                };
                cl::Clasp probe = cl::makeClasp(s);
                frameA = frameAt(ends1, false, 0);
                frameB = frameAt(ends0, true, probe.length);
                twoFrames = true;
                where = "on the chain's ends";
            } else if (role == "clasp") {
                // A piece's own clasp, replaced: along the line between its neighbouring parts, facing out of the piece.
                const std::string pid = stringOf(*t, jewelry::piece::kIdKey);
                ON_BoundingBox cb, all;
                std::vector<ON_3dPoint> others;
                for (const auto& o : doc.objects()) {
                    if (!o.geometry || (pid.empty() ? o.id != m_target : stringOf(o, jewelry::piece::kIdKey) != pid)) continue;
                    const ON_BoundingBox bb = o.geometry->BoundingBox();
                    all.Union(bb);
                    if (stringOf(o, jewelry::fit::kRoleKey) == "clasp") cb.Union(bb), removed.push_back(o.id);
                    else others.push_back(bb.Center());
                }
                const ON_3dPoint c = cb.Center();
                std::sort(others.begin(), others.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(c) < b.DistanceTo(c); });
                ON_3dVector z = c - all.Center();
                if (!z.Unitize()) z = ctx.cplane.zaxis;
                ON_3dVector x = others.size() >= 2 ? others[0] - others[1] : ON_3dVector::XAxis;
                // The two nearest on either side: the nearest, and the nearest beyond the clasp from it.
                for (size_t i = 1; i < others.size(); ++i)
                    if ((others[i] - c) * (others[0] - c) < 0) {
                        x = others[i] - others[0];
                        break;
                    }
                x = x - (x * z) * z;
                if (!x.Unitize()) x = ON_CrossProduct(z, ON_3dVector::ZAxis), x.Unitize();
                // As wide as the clasp it replaces.
                const ON_3dVector y = ON_CrossProduct(z, x);
                double wy = 0;
                for (int i = 0; i < 8; ++i) wy = std::max(wy, std::abs((cb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1) - c) * y));
                if (!given("Width")) s.chainWidth = std::max(1e-6, (2 * wy - 2 * s.minWall) / 1.3);
                s.jumpRings = false;
                cl::Clasp probe = cl::makeClasp(s);
                frameA = ON_Plane(c - 0.5 * probe.length * x, x, y);
                where = "in place of the piece's clasp";
            } else if (t->geometry) {
                // A ring to hang it from: the clasp's jump ring round the ring's wire, at its point farthest from what it
                // belongs to (or from the model's middle).
                ON_3dPoint c;
                ON_3dVector n;
                double R = 0, w = 0;
                if (!ringOf(*t->geometry, c, n, R, w)) return cancelled("That is not a chain made by Chain, a piece's clasp or a ring.");
                const std::string pid = stringOf(*t, jewelry::piece::kIdKey);
                ON_BoundingBox all;
                for (const auto& o : doc.objects())
                    if (o.geometry && o.id != m_target && (pid.empty() || stringOf(o, jewelry::piece::kIdKey) == pid)) all.Union(o.geometry->BoundingBox());
                ON_3dVector out = all.IsValid() ? c - all.Center() : ctx.cplane.yaxis;
                out = out - (out * n) * n;
                if (!out.Unitize()) out = ON_CrossProduct(n, ON_3dVector::ZAxis), out.Unitize();
                const ON_3dPoint wirePt = c + R * out;
                ON_3dVector y = ON_CrossProduct(n, out);
                y.Unitize();
                frameA = ON_Plane(wirePt, out, y);
                if (!given("Width")) s.chainWidth = std::max(4 * w, d.chainWidth * 0.5);
                s.wire = w;
                where = "hung from the ring";
            }
        }
        cl::Clasp c = cl::makeClasp(s);
        if (!c.why.empty()) return cancelled(c.why);
        // Placed: the clasp half at frame A, the mate at B (two free ends) or with it.
        std::vector<cp::BuiltPart> parts;
        {
            cl::Clasp half;
            for (auto& p : c.parts) half.parts.push_back(std::move(p));
            cp::placeClasp(half, frameA);
            for (auto& p : half.parts) parts.push_back({p.role, std::move(p.brep)});
            cl::Clasp mate;
            for (auto& p : c.mate) mate.parts.push_back(std::move(p));
            // Frame B is the clasp's own frame seen from the other end (its x = length point on that end's wire).
            cp::placeClasp(mate, twoFrames ? frameB : frameA);
            for (auto& p : mate.parts) parts.push_back({p.role, std::move(p.brep)});
        }
        for (ObjectId id : removed) doc.remove(id);
        auto ids = addParts(doc, parts, std::string("Clasp / ") + word("Type"));
        groupThem(doc, ids);
        doc.setSelection(ids);
        std::string msg = word("Type") + (s.open ? " (open)" : "") + (where.empty() ? "" : " " + where) + ": " + c.sizes + ".";
        for (const auto& ch : c.checks) msg += " " + std::string(1, char(std::toupper(ch[0]))) + ch.substr(1) + ".";
        msg += " " + st::scaleWords(sc, guessed, diag, doc.units()) + ".";
        return done(msg);
    }
};

}  // namespace
}  // namespace dn::jewel66f

DN_COMMAND("Chain", dn::jewel66f::ChainCommand())
DN_COMMAND("Clasp", dn::jewel66f::ClaspCommand())

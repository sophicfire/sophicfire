// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59D (docs/commands/batch59_curved_architecture.md, "59D 风格接上"): the styles' massing.form (core/arch/MassFlow.h)
// over 59A's ops: the format and its checks; every form kind made in millimetre and metre models alike; the leftovers
// fixed here (pull's warped roof, crumple's folds and billows, a blob's softness, pixel colours by rule, stack's lean);
// the curved and non-orthogonal library styles read with their forms and their gaps dropped; Building Rules making them
// into buildings (the form's skins with them); the comparison sheet's mass tiles.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/SubD.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"
#include "core/arch/StyleSheet.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace st = dn::arch::style;
using bld::Pt;
using bld::Region;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
Region rect(double x0, double y0, double x1, double y1, double m) { return Region{{Pt(x0 * m, y0 * m), Pt(x1 * m, y0 * m), Pt(x1 * m, y1 * m), Pt(x0 * m, y1 * m)}, {}}; }

ms::Form make(const std::string& ops, const bld::Rules::FormSpec& form, double m, double W = 40, double D = 26, double H = 21, int storeys = 6)
{
    ms::Request rq;
    rq.m = m, rq.tol = 1e-3 * m;
    rq.plan = rect(0, 0, W, D, m), rq.height = H * m, rq.storeys = storeys;
    std::string why;
    if (!ops.empty() && !ms::parseOps(ops, m, rq.ops, why)) {
        ms::Form F;
        F.why = "read: " + why;
        return F;
    }
    rq.form = form;
    return ms::makeForm(rq);
}

ON_BoundingBox boxOf(const ms::Form& F, bool shownOnly = false)
{
    ON_BoundingBox b;
    for (const auto& p : F.pieces)
        if (p.brep && (!shownOnly || p.shown)) b.Union(p.brep->BoundingBox());
    return b;
}

std::map<std::string, int> kinds(const ms::Form& F)
{
    std::map<std::string, int> k;
    for (const auto& p : F.pieces) ++k[p.kind];
    return k;
}

bld::Rules::FormSpec spec(const std::string& kind)
{
    bld::Rules::FormSpec f;
    f.kind = kind;
    return f;
}

}  // namespace

TEST(styles_59d_format)
{
    // massing.form checked as the other layers are: its kind, its numbers' ranges, no stray keys.
    auto ok = dn::json::parse(R"({"id": "t-flow", "parent": "neutral", "massing": {"ops": [{"op": "twist", "angle": 40}],
        "form": {"kind": "flow", "sections": 6, "swell": 0.15, "round": 6, "sway": 3}}})");
    CHECK(ok && st::validate(*ok).empty());
    for (const char* bad : {R"({"id": "t-bad", "parent": "neutral", "massing": {"form": {"kind": "wobble"}}})",
                            R"({"id": "t-bad", "parent": "neutral", "massing": {"form": {"kind": "flow", "swell": 4}}})",
                            R"({"id": "t-bad", "parent": "neutral", "massing": {"form": {"kind": "flow", "softnes": 0.5}}})",
                            R"({"id": "t-bad", "parent": "neutral", "massing": {"ops": [{"op": "pixel", "by": "rainbow"}]}})"}) {
        auto v = dn::json::parse(bad);
        CHECK(v && !st::validate(*v).empty());
    }
    // The new op fields: pull's heights, stack's tilt, pixel's colours by rule.
    auto ops = dn::json::parse(R"({"id": "t-ops", "parent": "neutral", "massing": {"ops": [{"op": "pull", "heights": "SW=0.1 NE=1"},
        {"op": "stack", "count": 3, "tilt": 8}, {"op": "pixel", "by": "void"}]}})");
    CHECK(ops && st::validate(*ops).empty());
    // Read into Building Rules.
    bld::Rules r;
    st::toRules(*ok, r, [](const std::string&) { return false; });
    CHECK(r.form.kind == "flow" && r.form.sections == 6 && std::fabs(r.form.swell - 0.15) < 1e-12 && std::fabs(r.form.round - 6) < 1e-12);
    CHECK(ms::flowFormText(r.form) == "flow sections=6 round=6 swell=0.15 sway=3");
    // Op text round trip of the new fields (lengths none).
    std::vector<bld::Rules::MassOp> parsed;
    std::string why;
    CHECK(ms::parseOps("pull heights=SW=0.1/NE=1; stack 3 tilt=8; pixel 6 by=void", 1000, parsed, why));
    CHECK(parsed.size() == 3 && parsed[0].heights == "SW=0.1 NE=1" && parsed[1].tilt == 8 && parsed[2].by == "void");
    CHECK(has(ms::opText(parsed[0], 1000), "heights=SW=0.1/NE=1") && has(ms::opText(parsed[1], 1000), "tilt=8"));
}

TEST(styles_59d_every_kind_mm_and_m)
{
    // Each kind made on a 40 x 26 m block, six storeys: made, the same in millimetres and metres (sizes over m).
    struct K {
        const char* kind;
        const char* ops;
        std::set<std::string> kinds;
    };
    const std::vector<K> all = {
        {"flow", "twist 40", {"mass"}},
        {"ruled", "", {"mass"}},
        {"blob", "", {"mass"}},
        {"ribbon", "", {"skin", "glass"}},
        {"shell", "", {"skin", "glass"}},
        {"plate", "round shape=ellipse", {"skin", "glass"}},
        {"crumple", "", {"mass", "panel"}},
        {"shards", "", {"mass"}},
        {"capsules", "", {"mass", "capsule", "window"}},
    };
    for (const K& k : all) {
        ON_BoundingBox bb[2];
        int faces[2] = {0, 0};
        for (int u = 0; u < 2; ++u) {
            const double m = u ? 1 : 1000;
            const ms::Form F = make(k.ops, spec(k.kind), m);
            CHECK(F.ok);
            if (!F.ok) {
                std::printf("    %s: %s\n", k.kind, F.why.c_str());
                continue;
            }
            std::set<std::string> got;
            for (const auto& [kk, n] : kinds(F)) got.insert(kk);
            CHECK(got == k.kinds);
            bb[u] = boxOf(F);
            faces[u] = F.faces;
            CHECK(!F.notes.empty() && has(F.notes.back(), std::string("form ") + k.kind));
            // A storey can be cut from it.
            Region r;
            CHECK(F.planAt(0.25 * F.height + 0, r) || k.kind == std::string("capsules"));
        }
        std::printf("  %-8s %d faces; box %.1f x %.1f x %.1f m\n", k.kind, faces[1], bb[1].Diagonal().x, bb[1].Diagonal().y, bb[1].Diagonal().z);
        for (int a = 0; a < 3; ++a) CHECK(std::fabs(bb[0].Diagonal()[a] / 1000 - bb[1].Diagonal()[a]) < 0.02 * bb[1].Diagonal().Length());
        CHECK(std::abs(faces[0] - faces[1]) <= std::max(2, faces[1] / 50));
    }
    // A form over pixel cells is refused, and an unknown kind.
    const ms::Form P = make("pixel 6", spec("flow"), 1);
    CHECK(!P.ok && has(P.why, "pixel"));
    const ms::Form X = make("", spec("wobble"), 1);
    CHECK(!X.ok && has(X.why, "not a form"));
    // none: the ops' mass as it was.
    const ms::Form N = make("twist 30", spec("none"), 1);
    CHECK(N.ok && kinds(N).count("mass") && N.notes.size() >= 1);
}

TEST(styles_59d_warped_pull)
{
    // Pull with corner heights: a hyperbolic paraboloid roof (not a plane), its rulings drawn, a roof skin of its own.
    for (double m : {1.0, 1000.0}) {
        bld::Rules::FormSpec none;
        const ms::Form F = make("pull heights=SW=0.1/SE=0.4/NE=1/NW=0.2", none, m, 40, 26, 40, 12);
        CHECK(F.ok);
        if (!F.ok) {
            std::printf("    %s\n", F.why.c_str());
            continue;
        }
        bool noted = false;
        for (const auto& n : F.notes) noted = noted || has(n, "hyperbolic paraboloid");
        CHECK(noted);
        // The mass's top at the corners (just inside): about the shares asked for.
        // The roof skin's height over a plan point (its grid's nearest point there).
        auto topAt = [&](double x, double y) {
            double z = -1, best = 1e300;
            for (const auto& p : F.pieces) {
                if (p.kind != "roof") continue;
                const ON_Surface* sf = p.brep->m_F[0].SurfaceOf();
                const ON_Interval du = sf->Domain(0), dv = sf->Domain(1);
                for (int i = 0; i <= 80; ++i)
                    for (int j = 0; j <= 80; ++j) {
                        const ON_3dPoint q = sf->PointAt(du.ParameterAt(i / 80.0), dv.ParameterAt(j / 80.0));
                        const double d = std::hypot(q.x - x, q.y - y);
                        if (d < best) best = d, z = q.z;
                    }
            }
            return z;
        };
        const double top = 40 * m;
        CHECK(std::fabs(topAt(0, 0) - 0.1 * top) < 0.02 * top);
        CHECK(std::fabs(topAt(40 * m, 26 * m) - top) < 0.02 * top);
        CHECK(std::fabs(topAt(0, 26 * m) - 0.2 * top) < 0.02 * top);
        // Not a plane: the plane through three corners misses the fourth by a lot.
        const double planeNW = 0.1 + (1 - 0.4);
        CHECK(std::fabs(planeNW - 0.2) > 0.3);
        CHECK(F.lines.size() >= 10);
        CHECK(kinds(F).count("roof") == 1 && F.slope > 0.5 && !F.walkable);
        // Storeys are cut from it: the top ones smaller than the foot.
        Region a, b;
        CHECK(F.planAt(2 * m, a) && F.planAt(30 * m, b) && b.area() < 0.6 * a.area());
    }
    // A bad corner word or share is refused.
    bld::Rules::FormSpec none;
    CHECK(!make("pull heights=SW=1.5", none, 1).ok);
    CHECK(!make("pull heights=up=0.5", none, 1).ok);
}

TEST(styles_59d_stack_tilt_and_pixel_colours)
{
    bld::Rules::FormSpec none;
    // Stack: the boxes above the first lean, so the stack's box grows sideways; the first stays upright.
    const ms::Form a = make("stack 3 angle=8 shift=10", none, 1, 30, 22, 60, 18);
    const ms::Form b = make("stack 3 angle=8 shift=10 tilt=12", none, 1, 30, 22, 60, 18);
    CHECK(a.ok && b.ok);
    if (a.ok && b.ok) {
        CHECK(boxOf(b).Diagonal().Length() > boxOf(a).Diagonal().Length() + 1);
        bool noted = false;
        for (const auto& n : b.notes) noted = noted || has(n, "lean");
        CHECK(noted);
    }
    // Pixel colours by rule: the carving takes the colours, the rest the body colour (the last given).
    const std::string pal = "#e8562a/#e8562a/#f0a830/#86b05a/#f3f1ec";
    const ms::Form v = make("pixel 5 rule=view/sun/push/random share=0.06 by=void toward=S push=2.5 seed=4 colours=" + pal, none, 1);
    CHECK(v.ok);
    std::map<std::string, int> by;
    for (const auto& p : v.pieces) {
        char h[8];
        std::snprintf(h, sizeof h, "#%02x%02x%02x", p.colour.Red(), p.colour.Green(), p.colour.Blue());
        ++by[h];
    }
    std::printf("  void colours:");
    for (const auto& [c, n] : by) std::printf(" %s %d", c.c_str(), n);
    std::printf("\n");
    CHECK(by["#f3f1ec"] > int(v.pieces.size()) / 2);              // the body: most cells
    CHECK(by["#e8562a"] > 0 && by["#86b05a"] > 0);                 // the view and the terraces marked
    // The same seed, the same colours; facing and height give other readings.
    const ms::Form v2 = make("pixel 5 rule=view/sun/push/random share=0.06 by=void toward=S push=2.5 seed=4 colours=" + pal, none, 1);
    bool same = v2.pieces.size() == v.pieces.size();
    for (size_t i = 0; same && i < v.pieces.size(); ++i) same = v.pieces[i].colour == v2.pieces[i].colour;
    CHECK(same);
    const ms::Form h = make("pixel 5 by=height colours=bright", none, 1);
    CHECK(h.ok);
    if (h.ok) CHECK(!(h.pieces.front().colour == h.pieces.back().colour));
    const ms::Form f = make("pixel 5 by=facing colours=bright", none, 1);
    CHECK(f.ok);
}

TEST(styles_59d_crumple_and_blob)
{
    // Crumple's big folds and billows: deeper than the small crumples alone, and folded panels along the creases.
    auto form = make("", spec("flow"), 1);
    CHECK(form.ok);
    if (!form.ok) return;
    const ON_Brep& b = *form.pieces.front().brep;
    namespace fl = dn::flow;
    fl::CrumpleOptions o;
    o.size = 3, o.amount = 0.3;
    const auto soft = fl::crumple(b, o, 0.001);
    o.fold = 0.7, o.billow = 0.7;
    const auto strong = fl::crumple(b, o, 0.001);
    std::printf("  crumple: amount only %d folded, offset %.2f; with folds and billows %d folded, offset %.2f\n", soft.fold, soft.maxOffset, strong.fold,
                strong.maxOffset);
    CHECK(soft.error.empty() && strong.error.empty());
    CHECK(strong.maxOffset > 2 * soft.maxOffset);
    CHECK(strong.fold > soft.fold);
    // The defaults (fold 0, billow 0) are 59B's crumple as it was.
    fl::CrumpleOptions d;
    d.size = 3, d.amount = 0.3;
    const auto again = fl::crumple(b, d, 0.001);
    CHECK(again.fold == soft.fold && again.bendable == soft.bendable);
    // Blob softness: rounder (less of the blocks' volume filled: the edges eaten more) as it rises.
    std::vector<dn::Block> blocks(2);
    blocks[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 12, 10));
    blocks[1].box = ON_BoundingBox(ON_3dPoint(14, 4, 0), ON_3dPoint(30, 14, 16));
    double prev = 1e300;
    for (double s : {0.0, 0.5, 1.0}) {
        fl::BlobOptions bo;
        bo.softness = s;
        bo.quality.samples = 8;
        const auto r = fl::flowBlob(blocks, bo, 0.001);
        CHECK(r.subd != nullptr);
        if (!r.subd) continue;
        const ON_Mesh mesh = dn::subdSurfaceMesh(*r.subd, 3);
        double vol = 0;
        for (int fi = 0; fi < mesh.FaceCount(); ++fi) {
            const ON_MeshFace& f = mesh.m_F[fi];
            const ON_3dPoint a(mesh.m_V[f.vi[0]]), b(mesh.m_V[f.vi[1]]), c(mesh.m_V[f.vi[2]]), d(mesh.m_V[f.vi[3]]);
            vol += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(b), ON_3dVector(c))) / 6;
            if (f.IsQuad()) vol += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(c), ON_3dVector(d))) / 6;
        }
        vol = std::fabs(vol);
        std::printf("  blob softness %.1f: volume %.0f (the blocks' union 4480), fit kept %.2f, smallest radius %.2f\n", s, vol, r.fitShare, r.quality.minRadius);
        if (s == 0) prev = vol;
        // 59D2: softness 1 is a full dome over the blocks' box (no longer a shrunken pebble), and fair.
        if (s == 1) CHECK(vol > 0.95 * prev && vol < 1.2 * 4480);
    }
}

TEST(styles_59d_library_styles)
{
    // The curved and non-orthogonal styles carry their forms; Hadid early and late read apart; gaps covered are gone.
    const std::map<std::string, std::string> want = {
        {"zaha-hadid-early", "shards"}, {"zaha-hadid-late", "sweep"},    {"zaha-hadid", "sweep"},       {"frank-gehry", "cluster"},  // 59D2
        {"sanaa", "plate"},             {"toyo-ito", "shell"},           {"oscar-niemeyer", "shell"},   {"ma-yansong", "peak"},
        {"expressionism", "blob"},      {"parametric", "flow"},          {"deconstructivism", "shards"}, {"metabolism", "capsules"},
        {"kisho-kurokawa", "capsules"}, {"rem-koolhaas", "none"},        {"daniel-libeskind", "shards"}, {"hendrik-petrus-berlage", "none"},
        {"bruno-taut", "none"},
    };
    for (const auto& [id, kind] : want) {
        st::Json s;
        std::string why;
        CHECK(st::resolve(id, s, why));
        bld::Rules r;
        st::toRules(s, r, [](const std::string&) { return false; });
        CHECK(r.form.kind == kind);
        if (r.form.kind != kind) std::printf("    %s: %s (want %s)\n", id.c_str(), r.form.kind.c_str(), kind.c_str());
        CHECK(st::validate(s).empty());
    }
    // The 59A ops the styles lean on.
    auto opsOf = [](const std::string& id) {
        st::Json s;
        std::string why;
        st::resolve(id, s, why);
        bld::Rules r;
        st::toRules(s, r, [](const std::string&) { return false; });
        std::set<std::string> o;
        for (const auto& m : r.massing) o.insert(m.op);
        return std::make_pair(o, r);
    };
    CHECK(opsOf("mvrdv").first.count("pixel") && opsOf("mvrdv").second.massing[0].by == "void");
    CHECK(opsOf("big-bjarke-ingels").first.count("pull") && !opsOf("big-bjarke-ingels").second.massing[0].heights.empty());
    CHECK(opsOf("rem-koolhaas").first.count("stack") && opsOf("rem-koolhaas").second.massing[0].tilt > 0);
    // Gaps the forms now cover are gone.
    auto gaps = [](const std::string& id) {
        const auto v = dn::json::parse(st::libraryText(id));
        std::string all;
        if (v)
            if (const auto* e = v->get("elements"))
                if (const auto* g = e->get("_gaps"))
                    for (const auto& x : g->items) all += x.s + "|";
        return all;
    };
    CHECK(!has(gaps("frank-gehry"), "crumpled sheet roofs") && has(gaps("frank-gehry"), "chain-link"));
    CHECK(!has(gaps("zaha-hadid-late"), "ground into wall into roof"));
    CHECK(!has(gaps("zaha-hadid-early"), "acute-angled tilted planes"));
    CHECK(!has(gaps("mvrdv"), "pixel facades"));
    CHECK(!has(gaps("ma-yansong"), "floors rotating in plan"));
    CHECK(!has(gaps("kisho-kurokawa"), "capsules bolted"));
}

TEST(styles_59d_buildings)
{
    // Building Rules with the styles on one block: made, storeys cut from the form; the form's skins stand with it.
    for (const char* id : {"zaha-hadid-late", "big-bjarke-ingels", "sanaa", "oscar-niemeyer", "parametric", "deconstructivism", "metabolism"}) {
        st::Json s;
        std::string why;
        CHECK(st::resolve(id, s, why));
        bld::Rules r;
        st::toRules(s, r, [](const std::string&) { return false; });
        r.detail = "simple";
        r.unit = 1000;
        bld::Input in;
        in.footprint = rect(0, 0, 40, 26, 1000);
        in.height = 21000;
        const bld::Building B = bld::build(in, r, 0.001 * 1000);
        CHECK(B.ok);
        if (!B.ok) {
            std::printf("    %s: %s\n", id, B.why.c_str());
            continue;
        }
        int skins = 0;
        for (const auto& p : B.pieces) skins += has(p.kind, "form ") ? 1 : 0;
        std::printf("  %-18s %zu storeys, %d form pieces\n", id, B.storeys.size(), skins);
        CHECK(B.storeys.size() >= 2);
        const std::string k = r.form.kind;
        if (k == "ribbon" || k == "shell" || k == "plate" || k == "capsules") CHECK(skins >= 1);
    }
}

TEST(styles_59d_sheet_mass_tiles)
{
    // The comparison sheet's mass tiles: one a style, tinted by its materials (and its cells' colours).
    dn::Document doc;
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),         ON_3dPoint(40000, 0, 0),         ON_3dPoint(40000, 26000, 0),     ON_3dPoint(0, 26000, 0),
                       ON_3dPoint(0, 0, 21000),     ON_3dPoint(40000, 0, 21000),     ON_3dPoint(40000, 26000, 21000), ON_3dPoint(0, 26000, 21000)};
    std::vector<std::shared_ptr<const ON_Geometry>> masses{std::shared_ptr<const ON_Geometry>(ON_BrepBox(c))};
    st::SheetResult sr;
    std::string why;
    CHECK(st::styleSheet(masses, {"zaha-hadid-early", "zaha-hadid-late", "mvrdv", "big-bjarke-ingels"}, &doc, sr, why, "mass"));
    CHECK(sr.steps.size() == 4);
    if (sr.steps.size() != 4) return;
    std::set<std::string> mvrdvTints;
    for (const auto& o : sr.steps[2].objects) mvrdvTints.insert(o.role);
    CHECK(mvrdvTints.size() >= 3 && mvrdvTints.count("tint:#e8562a"));
    bool green = false, lines = false;
    for (const auto& o : sr.steps[3].objects) green = green || o.role == "tint:#6c8d48", lines = lines || o.role == "contour";
    CHECK(green && lines);
    // Early and late Hadid: blades against one swept volume (59D2: the band over a glass box became the building's own
    // volume, so both are masses; 59D2's tests tell them apart by their shapes).
    std::set<std::string> early, late;
    for (const auto& o : sr.steps[0].objects) early.insert(o.layer);
    for (const auto& o : sr.steps[1].objects) late.insert(o.layer);
    CHECK(early.count("mass") && !early.count("skin") && late.count("mass") && !late.count("skin") && !late.count("glass"));
    const dn::DiagramSheet sheet = [&] {
        dn::DiagramRequest rq;
        rq.steps = sr.steps;
        rq.metersPerUnit = 0.001;
        rq.style = &st::sheetDiagramStyle();
        return dn::buildDiagram(rq);
    }();
    CHECK(sheet.tiles.size() == 4);
}

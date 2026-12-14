// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61F (docs/commands/batch61_form_styles.md "61F"): every form language distilled to the features without which it is
// not itself, each made by moves of its own, and no two coming out alike. The new moves (body: one smooth lofted body;
// perforate: a strict grid of holes or slots; boss pattern=grid) and the pits measure; every language writes its own
// 3-5 features; the ready-made pictures' measures (data/form_styles/previews/<id>.json) keep every pair of languages
// apart on the test box, a parent and its child too (tools/form_styles/distinctness.py does the full check on four
// shapes with the pictures).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "core/BoundingBox.h"
#include "core/FormMoves.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace fm = dn::form;
namespace fs = dn::style;
using Json = dn::json::Value;

namespace {

std::shared_ptr<const ON_Geometry> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                       ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

fm::MovesRun runOps(const ON_Geometry& g, const std::string& opsJson)
{
    const auto style = dn::json::parse("{\"id\": \"t61f\", \"sequence\": {\"ops\": " + opsJson + "}}");
    Json ops;
    std::string why;
    fm::opsOf(*style, Json::object(), ops, why);
    fm::RunOptions o;
    o.stepSeconds = 60, o.totalSeconds = 120;
    return fm::runMoves(g, ops, *style, o);
}

double measure(const ON_Geometry& g, const std::string& name)
{
    for (const auto& [k, v] : fm::measureAll(g, 0.001))
        if (k == name) return v;
    return -1;
}

std::string slurp(const std::filesystem::path& p)
{
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Counts and ratios that grow without bound are compared on a log scale (as tools/form_styles/distinctness.py does).
bool logScale(const std::string& m)
{
    static const std::set<std::string> L = {"elongation", "flatness", "upright", "face_count", "pits", "bosses", "pieces", "repeat", "slab_levels",
                                            "creases", "seam_lines", "through_holes", "recesses", "chamfers", "bands", "dips", "fillet_tiers",
                                            "symmetry_planes", "feature_lines"};
    return L.count(m) > 0;
}

}  // namespace

TEST(form61f_new_moves)
{
    const auto b = box(120, 40, 24);
    // body: one smooth closed body sized by the box, which then takes a taper (a filleted box does not).
    {
        const auto r = runOps(*b, R"([{"op": "body", "round": 0.85, "nose": 0.3, "tail": 0.05, "scale": 0.25, "flat": 0.5},
                                     {"op": "taper", "scale": 0.6}])");
        CHECK(r.steps.size() == 2);
        CHECK(r.steps[0].status == "done");
        CHECK(r.steps[1].status == "done");
        CHECK(r.result != nullptr);
        if (r.result) {
            const ON_Brep* br = ON_Brep::Cast(r.result.get());
            CHECK(br && br->IsSolid());
            const ON_Geometry* first = r.steps[0].geometry ? r.steps[0].geometry.get() : r.result.get();
            const ON_BoundingBox bb = dn::tightBoxIn({first}, ON_xy_plane);
            CHECK(bb.Diagonal().x > 100 && bb.Diagonal().x < 125);
            std::printf("  form61f body: z %.3f..%.3f, hard edges %.3f, end taper %.3f\n", bb.m_min.z, bb.m_max.z, measure(*r.result, "hard_edge_share"),
                        measure(*r.result, "end_taper"));
            CHECK(std::fabs(bb.m_min.z) < 0.5);  // flat: on the ground
            CHECK(measure(*r.result, "hard_edge_share") < 0.1);
            CHECK(measure(*r.result, "end_taper") < 0.5);
        }
    }
    // perforate: a strict grid of blind holes, counted back as pits; slots too; the box stays one piece.
    {
        const auto r = runOps(*b, R"([{"op": "perforate", "on": "top", "pattern": "grid", "count": 4, "rows": 3, "at": 0.1, "span": 0.4,
                                       "margin": 0.2, "size": 0.2, "depth": 0.2}])");
        CHECK(r.steps.size() == 1 && r.steps[0].status == "done");
        if (r.result) {
            CHECK(measure(*r.result, "pits") == 12);
            CHECK(measure(*r.result, "through_holes") == 0);
            CHECK(fm::pieceCount(*r.result) == 1);
        }
        const auto s = runOps(*b, R"([{"op": "perforate", "on": "top", "pattern": "grid", "shape": "slot", "count": 5, "rows": 1, "at": 0.5,
                                       "span": 0.3, "margin": 0.25, "size": 0.1, "depth": 0.2}])");
        CHECK(s.steps.size() == 1 && s.steps[0].status == "done");
        if (s.result) CHECK(measure(*s.result, "face_count") >= 6 + 5 * 5);
    }
    // boss pattern=grid: count columns by rows.
    {
        const auto r = runOps(*b, R"([{"op": "boss", "on": "top", "pattern": "grid", "count": 2, "rows": 2, "at": 0.75, "span": 0.15, "margin": 0.3,
                                       "size": 0.3, "depth": 0.1}])");
        CHECK(r.steps.size() == 1 && r.steps[0].status == "done");
        if (r.result) CHECK(measure(*r.result, "bosses") == 4);
    }
    CHECK(fm::moveKind("body") && fm::moveKind("body")->made);
    CHECK(fm::moveKind("perforate") && fm::moveKind("perforate")->made);
    CHECK(fm::measureKind("pits") != nullptr);
}

TEST(form61f_every_language_has_its_own_features)
{
    // Each library language writes its own 3-5 features (not inherited from its parent), in both languages, and none
    // of them is word for word another language's.
    const std::filesystem::path dir = std::filesystem::path(DNURBS_SOURCE_DIR) / "data" / "form_styles";
    std::map<std::string, std::string> seen;
    int languages = 0;
    for (const std::string& id : fm::previews::previewIds()) {
        const auto j = dn::json::parse(slurp(dir / (id + ".json")));
        CHECK(j.has_value());
        if (!j) continue;
        ++languages;
        const Json* about = j->get("about");
        const Json* f = about ? about->get("features") : nullptr;
        const Json* fz = about ? about->get("features_zh") : nullptr;
        const bool ok = f && fz && f->isArray() && fz->isArray() && f->items.size() >= 3 && f->items.size() <= 5 && fz->items.size() == f->items.size();
        if (!ok) std::printf("  form61f: %s does not write 3-5 features of its own (features, features_zh)\n", id.c_str());
        CHECK(ok);
        if (!ok) continue;
        for (const Json& x : f->items) {
            const auto [it, fresh] = seen.insert({x.s, id});
            if (!fresh) std::printf("  form61f: %s and %s share the feature \"%s\"\n", it->second.c_str(), id.c_str(), x.s.c_str());
            CHECK(fresh);
        }
    }
    CHECK(languages >= 34);
}

TEST(form61f_languages_distinct_on_the_box)
{
    // The ready-made pictures' measures on the test box: every pair of languages differs by at least kLeast (the mean
    // over the measures of the difference over the measure's spread, as tools/form_styles/distinctness.py's geometry,
    // on the box alone), a parent and its child too. The pictures and the other three shapes are the tool's check.
    namespace pv = dn::form::previews;
    const std::filesystem::path dir = std::filesystem::path(DNURBS_SOURCE_DIR) / "data" / "form_styles" / "previews";
    std::map<std::string, std::map<std::string, double>> v;
    for (const std::string& id : pv::previewIds()) {
        pv::Meta m;
        std::string why;
        if (!pv::readMeta(slurp(dir / (id + ".json")), m, why) || m.measures.empty()) {
            std::printf("  form61f: %s's picture has no measures: re-run make_previews.py\n", id.c_str());
            CHECK(false);
            continue;
        }
        for (const auto& [k, x] : m.measures) v[id][k] = logScale(k) ? std::log1p(std::max(0.0, x)) : x;
    }
    std::map<std::string, double> spread;
    {
        std::map<std::string, std::vector<double>> all;
        for (const auto& [id, ms] : v)
            for (const auto& [k, x] : ms) all[k].push_back(x);
        for (const auto& [k, xs] : all) {
            double mu = 0, sd = 0;
            for (double x : xs) mu += x / double(xs.size());
            for (double x : xs) sd += (x - mu) * (x - mu) / double(xs.size());
            spread[k] = std::max(std::sqrt(sd), 1e-3);
        }
    }
    constexpr double kLeast = 0.25;
    double closest = 1e9;
    std::string which;
    int under = 0;
    for (auto a = v.begin(); a != v.end(); ++a)
        for (auto b = std::next(a); b != v.end(); ++b) {
            double sum = 0;
            int n = 0;
            for (const auto& [k, sd] : spread) {
                const auto ia = a->second.find(k), ib = b->second.find(k);
                if (ia == a->second.end() && ib == b->second.end()) continue;
                sum += (ia == a->second.end() || ib == b->second.end()) ? 1.0 : std::min(std::fabs(ia->second - ib->second) / sd, 3.0);
                ++n;
            }
            const double d = n ? sum / n : 0;
            if (d < closest) closest = d, which = a->first + " / " + b->first;
            if (d < kLeast) {
                ++under;
                std::printf("  form61f: %s and %s come out alike on the box (%.3f, needs %.2f)\n", a->first.c_str(), b->first.c_str(), d, kLeast);
            }
        }
    std::printf("  form61f: closest pair on the box %s (%.3f)\n", which.c_str(), closest);
    CHECK(under == 0);
    // The pair the user pointed at stays well apart.
    if (v.count("restrained-industrial") && v.count("dieter-rams")) {
        double sum = 0;
        int n = 0;
        for (const auto& [k, sd] : spread) {
            const auto& A = v["restrained-industrial"];
            const auto& B = v["dieter-rams"];
            if (!A.count(k) || !B.count(k)) continue;
            sum += std::min(std::fabs(A.at(k) - B.at(k)) / sd, 3.0), ++n;
        }
        CHECK(n > 0 && sum / n > 2 * kLeast);
    }
}

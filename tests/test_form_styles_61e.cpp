// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61E (docs/commands/batch61_form_styles.md "61E"): the Form language window's fixes. The diagram's outline keeps the
// edges lying on the ground (a box on the ground shows all nine of its visible edges, in each line mode the diagrams
// use); the ready-made preview pictures (data/form_styles/previews) are fresh for their languages' JSON; a language run
// can be cancelled and reports its progress; a run made elsewhere is applied to the model as it is (Build off the UI
// thread).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

std::shared_ptr<const ON_Geometry> box(double x, double y, double z, double z0 = 0)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, z0), ON_3dPoint(x, 0, z0), ON_3dPoint(x, y, z0), ON_3dPoint(0, y, z0),
                       ON_3dPoint(0, 0, z0 + z), ON_3dPoint(x, 0, z0 + z), ON_3dPoint(x, y, z0 + z), ON_3dPoint(0, y, z0 + z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

double distToPolyline(const ON_2dPoint& p, const std::vector<ON_2dPoint>& l)
{
    double best = 1e300;
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        const ON_2dVector ab = l[i + 1] - l[i];
        const double l2 = ab * ab;
        const double t = l2 > 0 ? std::clamp(((p - l[i]) * ab) / l2, 0.0, 1.0) : 0.0;
        best = std::min(best, (l[i] + t * ab).DistanceTo(p));
    }
    return best;
}

// The box's edges seen from the diagram's eye (+x, -y, up): the four of the top, the three upright ones not behind it
// and the two at its foot in front. Each is covered by the tile's solid lines at nine places along it; the ones that
// are not, named.
std::vector<std::string> missingEdges(const dn::DiagramSheet& sh, double x, double y, double z, double z0 = 0)
{
    // A box sunk into the ground is drawn from the ground up: its foot is where the ground cuts it.
    const double zb = std::max(z0, 0.0);
    const ON_3dPoint P[8] = {ON_3dPoint(0, 0, zb), ON_3dPoint(x, 0, zb), ON_3dPoint(x, y, zb), ON_3dPoint(0, y, zb),
                             ON_3dPoint(0, 0, z0 + z), ON_3dPoint(x, 0, z0 + z), ON_3dPoint(x, y, z0 + z), ON_3dPoint(0, y, z0 + z)};
    const std::pair<int, int> edges[9] = {{4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {0, 1}, {1, 2}};
    const char* names[9] = {"top front", "top right", "top back", "top left", "upright front-left", "upright front-right",
                            "upright back-right", "foot front", "foot right"};
    std::vector<std::string> out;
    if (sh.tiles.empty()) return {"no tile"};
    const dn::DiagramTile& t = sh.tiles.front();
    std::vector<const dn::DiagramItem*> lines;
    for (const auto& it : t.items)
        if (it.kind == dn::DiagramItem::Kind::Polyline && it.layer == "line" && it.dash.empty()) lines.push_back(&it);
    for (int e = 0; e < 9; ++e) {
        int missing = 0;
        for (int k = 1; k <= 9; ++k) {
            const double f = k / 10.0;
            const ON_3dPoint q = P[edges[e].first] + f * (P[edges[e].second] - P[edges[e].first]);
            const ON_2dPoint s = sh.project(t, q);
            double best = 1e300;
            for (const auto* l : lines)
                for (const auto& ring : l->rings) best = std::min(best, distToPolyline(s, ring));
            if (best > 1.0) ++missing;  // a sheet unit (a tile is 310 wide)
        }
        if (missing > 1) out.push_back(std::string(names[e]) + " (" + std::to_string(missing) + " of 9 places)");
    }
    return out;
}

dn::DiagramSheet drawn(std::shared_ptr<const ON_Geometry> g, const std::string& outline, const std::string& role, const dn::DiagramStyle* style)
{
    dn::DiagramStep s;
    dn::DiagramObject o;
    o.geometry = std::move(g);
    o.outline = outline;
    o.role = role;
    s.objects.push_back(o);
    s.title = "BOX";
    dn::DiagramRequest rq;
    rq.steps = {s};
    rq.style = style;
    rq.metersPerUnit = 0.001;
    return dn::buildDiagram(rq);
}

}  // namespace

TEST(form61e_box_on_the_ground_has_all_nine_edges)
{
    // The user's report (61E item 1): the lines at the foot, by the pale ground plate, were not drawn: the language had
    // grown the box about its middle, so it reached below the ground, and the diagram (which keeps what stands above the
    // ground) drew no line where the ground cut it. In every line mode the diagrams use, in the form sheet's style and the
    // default grammar: standing on the ground, lifted off it, and sunk into it (the case of the report).
    for (const dn::DiagramStyle* st : {&fm::formSheetStyle(), &dn::diagramStyle()})
        for (const std::string outline : {"", "weighted", "weighted-fine"})
            for (const std::string role : {"", "tint:#e0d8cc"})
                for (double z0 : {0.0, 5.0, -5.0}) {
                    const auto miss = missingEdges(drawn(box(120, 40, 24, z0), outline, role, st), 120, 40, 24, z0);
                    for (const auto& m : miss)
                        std::printf("  missing: %s (style %s, outline \"%s\", role \"%s\", z0 %g)\n", m.c_str(), st->id.c_str(), outline.c_str(), role.c_str(), z0);
                    CHECK(miss.empty());
                }
    // The test box itself, as the window's previews draw it.
    const auto tb = fm::testShape("box");
    CHECK(tb != nullptr);
    if (tb) {
        const auto miss = missingEdges(drawn(tb, "weighted", "tint:#e0d8cc", &fm::formSheetStyle()), 120, 40, 24);
        for (const auto& m : miss) std::printf("  missing (test box): %s\n", m.c_str());
        CHECK(miss.empty());
    }
}

TEST(form61e_previews_fresh)
{
    // Each library language's ready-made picture (data/form_styles/previews) was made from its JSON as it is now.
    namespace pv = dn::form::previews;
    const std::filesystem::path dir = std::filesystem::path(DNURBS_SOURCE_DIR) / "data" / "form_styles" / "previews";
    const auto ids = pv::previewIds();
    CHECK(ids.size() >= 30);
    int stale = 0;
    for (const std::string& id : ids) {
        const auto png = dir / (id + ".png"), meta = dir / (id + ".json");
        std::string problem;
        pv::Meta m;
        if (!std::filesystem::exists(png) || !std::filesystem::exists(meta)) problem = "has no picture";
        else {
            std::ifstream f(meta);
            std::stringstream ss;
            ss << f.rdbuf();
            std::string why;
            if (!pv::readMeta(ss.str(), m, why)) problem = "has an unreadable " + meta.filename().string() + " (" + why + ")";
            else if (m.hash != pv::languageHash(id)) problem = "changed since its picture was made";
            else if (!m.made) problem = "was not made when its picture was made (" + m.why + ")";
        }
        if (!problem.empty()) {
            ++stale;
            std::printf("  form61e: %s %s: re-run make_previews.py (python3 tools/form_styles/make_previews.py, then rebuild)\n", id.c_str(), problem.c_str());
        }
    }
    CHECK(stale == 0);
    // Nothing left over from a language that is gone.
    int extra = 0;
    if (std::filesystem::exists(dir))
        for (const auto& e : std::filesystem::directory_iterator(dir)) {
            std::string stem = e.path().stem().string();
            // Card FORMUSE: the preview set, <id>@<shape> for each of the other bases.
            if (const size_t at = stem.find('@'); at != std::string::npos) {
                const std::string shape = stem.substr(at + 1);
                bool known = false;
                for (const char* sh : pv::kSetShapes) known = known || shape == sh;
                stem = known ? stem.substr(0, at) : std::string();
            }
            if (std::find(ids.begin(), ids.end(), stem) == ids.end()) {
                ++extra;
                std::printf("  form61e: %s is no language's picture now: re-run make_previews.py\n", e.path().filename().string().c_str());
            }
        }
    CHECK(extra == 0);
    // The meta reads back as written.
    pv::Meta m;
    m.id = "x", m.hash = "0123456789abcdef", m.passed = 2, m.total = 3, m.done = 4, m.steps = 5, m.made = true;
    m.gaps = {"step 3 groove: no"};
    m.misses = {"fillet_tiers: 1, needs at least 2"};
    pv::Meta back;
    std::string why;
    CHECK(pv::readMeta(pv::metaJson(m), back, why));
    CHECK(back.id == "x" && back.hash == m.hash && back.passed == 2 && back.total == 3 && back.done == 4 && back.steps == 5 && back.made);
    CHECK(back.gaps == m.gaps && back.misses == m.misses);
    // The hash follows the JSON with its parents: two languages differ, one language is the same twice.
    CHECK(pv::languageHash("streamline") == pv::languageHash("streamline"));
    CHECK(pv::languageHash("streamline") != pv::languageHash("henry-moore"));
    CHECK(pv::languageHash("no-such-language").empty());
}

TEST(form61e_run_cancels_and_says_its_progress)
{
    const auto tb = fm::testShape("box");
    CHECK(tb != nullptr);
    if (!tb) return;
    // Progress: each step said, in order, on the run's thread.
    std::vector<int> seen;
    int total = 0;
    const fm::LanguageRun all = fm::runLanguage(*tb, "brutalist-hard-surface", 0.001, 10, 25, nullptr, [&](int s, int n, const std::string& op) {
        seen.push_back(s);
        total = n;
        CHECK(!op.empty());
    });
    CHECK(all.ok && all.moves != nullptr && !all.cancelled);
    CHECK(total == all.steps && int(seen.size()) == all.steps);
    for (size_t i = 0; i < seen.size(); ++i) CHECK(seen[i] == int(i) + 1);
    // Cancelled before step 3 (the flag turned from the progress, as a Cancel button would from another thread): no
    // later step runs, the run says so and has nothing to show.
    std::atomic<bool> cancel{false};
    int last = 0;
    const fm::LanguageRun cut = fm::runLanguage(*tb, "brutalist-hard-surface", 0.001, 10, 25, &cancel, [&](int s, int, const std::string&) {
        last = s;
        if (s == 2) cancel = true;
    });
    CHECK(cut.cancelled && !cut.ok && cut.why == "cancelled" && last == 2 && cut.moves == nullptr);
    // A run made elsewhere (the window's thread) put into a document as it is: the same steps, one undo step each.
    dn::Document doc;
    const dn::ObjectId src = doc.add(*tb);
    std::string why;
    CHECK(fm::shapeToRun(doc, src, why) == doc.find(src)->geometry);
    Json style;
    CHECK(fm::languageOfToken("brutalist-hard-surface", style, why));
    fm::ApplyOptions o;
    o.styleText = "brutalist-hard-surface";
    o.precomputed = all.moves.get();
    const fm::ApplyResult r = fm::applyToDocument(doc, src, style, o);
    CHECK(r.why.empty() && r.result != 0);
    CHECK(r.undoSteps == all.done + 1);
    if (const dn::Object* res = doc.find(r.result); res && all.result) {
        ON_BoundingBox a, b;
        res->geometry->GetBoundingBox(a, false);
        all.result->GetBoundingBox(b, false);
        CHECK(a.m_min.DistanceTo(b.m_min) < 1e-6 && a.m_max.DistanceTo(b.m_max) < 1e-6);
    }
}

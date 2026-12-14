// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): jewelry types and styles with recognition criteria. The
// library and its format; the jewelry measures, registered and in the format; the four test pieces (a US 7 ring with a
// 6.5 mm round centre, a 20 mm pendant, a pair of 12 mm earrings, a 60 mm bangle); every entry's own criteria pass on its
// pieces and fail somewhere on each close relative's (no look-alikes); check style_fit kind=jewelry on what JewelryStyle
// built into a document; the command on a ring circle; weights; the ready-made pictures fresh for their entries' JSON.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPreviews.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"
#include "core/ModelCheck.h"
#include "core/arch/ArchFit.h"
#include "core/StyleFit.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace jw = dn::jewelry;
namespace jf = dn::jewelry::fit;
namespace pv = dn::jewelry::previews;
using Json = dn::json::Value;

namespace {

Json resolved(const std::string& id)
{
    Json st;
    std::string why;
    jw::library().resolve(id, st, why);
    return st;
}

const Json* criteriaOf(const Json& st)
{
    const Json* r = st.get("recognition");
    return r ? r->get("criteria") : nullptr;
}

std::map<std::string, double> measured(const jw::Piece& p)
{
    std::map<std::string, double> m;
    for (const auto& [k, v] : jf::measureAll(p)) m[k] = v;
    return m;
}

}  // namespace

TEST(jewelry66a_measures_registered_and_in_the_format)
{
    const std::vector<std::string> names = jf::measureNames();
    CHECK(names.size() == 24);
    for (const std::string& n : names) {
        const dn::form::MeasureKind* k = dn::form::measureKind(n);
        CHECK(k != nullptr);
        if (k) CHECK(k->what.find("[jewelry]") != std::string::npos);
    }
    std::set<std::string> inSchema;
    if (const Json* l = jw::schema().get("layers"))
        if (const Json* rec = l->get("recognition"))
            if (const Json* c = rec->get("criteria"))
                if (const Json* it = c->get("items"))
                    if (const Json* f = it->get("fields"))
                        if (const Json* m = f->get("measure"))
                            if (const Json* v = m->get("values"))
                                for (const Json& x : v->items) inSchema.insert(x.s);
    CHECK(inSchema == std::set<std::string>(names.begin(), names.end()));
    // None takes the place of a form language's or an architecture measure of the same name.
    std::set<std::string> others;
    for (const std::string& n : dn::arch::fit::measureNames()) others.insert(n);
    if (const Json* l = dn::style::forms().schema().get("layers"))
        if (const Json* rec = l->get("recognition"))
            if (const Json* c = rec->get("criteria"))
                if (const Json* it = c->get("items"))
                    if (const Json* f = it->get("fields"))
                        if (const Json* m = f->get("measure"))
                            if (const Json* v = m->get("values"))
                                for (const Json& x : v->items) others.insert(x.s);
    CHECK(others.size() > 40);
    for (const std::string& n : names) {
        if (others.count(n)) std::printf("  %s is another kind's measure too\n", n.c_str());
        CHECK(others.count(n) == 0);
    }
    // The moves the format names are the ones the build layer knows.
    std::set<std::string> movesInSchema;
    if (const Json* l = jw::schema().get("layers"))
        if (const Json* b = l->get("build"))
            if (const Json* ms = b->get("moves"))
                if (const Json* it = ms->get("items"))
                    if (const Json* f = it->get("fields"))
                        if (const Json* m = f->get("move"))
                            if (const Json* v = m->get("values"))
                                for (const Json& x : v->items) movesInSchema.insert(x.s);
    CHECK(movesInSchema == std::set<std::string>(jw::moveNames().begin(), jw::moveNames().end()));
    // A form shape measured with a jewelry measure says why not.
    Json style = Json::object();
    Json crit = Json::array();
    Json c = Json::object();
    c.set("measure", Json::string("bead_share"));
    c.set("min", Json::number(0.2));
    crit.push(c);
    Json rec = Json::object();
    rec.set("criteria", crit);
    style.set("recognition", rec);
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 1)));
    const dn::form::FitResult r = dn::form::styleFit(*b, style, 0.001);
    CHECK(r.rows.size() == 1 && !r.rows[0].measured && r.rows[0].miss.find("kind=jewelry") != std::string::npos);
    // The shared lookup finds the library by its kind.
    // Card 66G: the whole style library (the seed and card 66D's entries) is the one registered.
    CHECK(dn::style::libraryOf("jewelry") == &jw::styleLibrary());
    CHECK(dn::style::kindOf("filigree") == "jewelry");
    CHECK(dn::style::kindOf("art-deco") == "arch");  // a name both have: architecture first, as before (give kind=jewelry)
}

TEST(jewelry66a_library_entries_have_criteria)
{
    const std::vector<std::string> ids = jw::library().libraryIds();
    CHECK(ids.size() >= 20);
    // This card's seed: ten types and ten styles in four blind groups of five (its baseline's sets, kept as they were).
    CHECK(jw::idsOfKind("type").size() == 10);
    CHECK(jw::idsOfKind("style").size() == 10);
    CHECK(jw::groups().size() == 4);
    for (const std::string& g : jw::groups()) CHECK(jw::groupMembers(g).size() == 5);
    // Card 66G: the library registered as kind "jewelry" is the whole one, read for its real counts: the seed's entries
    // and card 66D's, 45 in all (10 types, 35 styles) in eight catalogue groups.
    const dn::style::Library* reg = dn::style::libraryOf("jewelry");
    CHECK(reg != nullptr);
    if (reg) {
        const std::vector<std::string> all = reg->libraryIds();
        int types = 0, styles = 0;
        for (const std::string& id : all) (jw::kindOfEntry(id) == "type" ? types : styles) += 1;
        CHECK(all.size() == jw::styleIds().size() && types == int(jw::idsOfKind("type").size()) && styles == int(all.size()) - types);
        CHECK(all.size() == 45 && types == 10 && styles == 35);
        const std::map<std::string, size_t> want = {{"ring-types", 5}, {"other-types", 5}, {"periods", 7}, {"modern", 5},
                                                    {"designers", 8}, {"techniques", 5}, {"china", 5}, {"world", 5}};
        CHECK(jw::styleGroups().size() == want.size());
        size_t members = 0;
        for (const std::string& g : jw::styleGroups()) {
            members += jw::styleGroupMembers(g).size();
            CHECK(want.count(g) && jw::styleGroupMembers(g).size() == want.at(g));
        }
        CHECK(members == all.size());
        for (const std::string& id : ids) CHECK(reg->written(id) != nullptr);
    }
    for (const char* want : {"solitaire", "halo", "three-stone", "eternity", "signet", "bezel-pendant", "stud", "hoop", "bangle", "art-deco",
                             "edwardian", "retro", "filigree", "repousse", "granulation"})
        CHECK(jw::library().written(want) != nullptr);
    const std::vector<std::string> measureList = jf::measureNames();
    const std::set<std::string> known(measureList.begin(), measureList.end());
    for (const std::string& id : ids) {
        const Json* w = jw::library().written(id);
        CHECK(w != nullptr);
        if (!w) continue;
        const std::vector<std::string> problems = jw::library().validate(*w);
        if (!problems.empty()) std::printf("  %s: %s\n", id.c_str(), problems.front().c_str());
        CHECK(problems.empty());
        const Json st = resolved(id);
        const Json* c = criteriaOf(st);
        CHECK(c && c->items.size() >= 3 && c->items.size() <= 5);
        if (c)
            for (const Json& x : c->items) {
                CHECK(known.count(x.str("measure")) == 1);
                CHECK(x.get("min") || x.get("max"));
                CHECK(!x.str("what").empty() && !x.str("what_zh").empty());
            }
        const std::string kind = dn::style::text(st, "about", "kind");
        CHECK(kind == "type" || kind == "style");
        CHECK(!dn::style::text(st, "about", "group").empty());
        CHECK(!dn::style::text(st, "about", "name_zh").empty());
        // A type names its piece, a style is shown on all four.
        CHECK((kind == "type") == !dn::style::text(st, "piece", "on").empty());
        const Json* about = st.get("about");
        CHECK(about && about->get("differs_from") && !about->get("differs_from")->items.empty());
    }
}

TEST(jewelry66a_test_pieces)
{
    std::string why;
    // The ring: US 7 inside, the 6.5 mm round centre position on its top.
    jw::Piece ring;
    CHECK(jw::buildId("solitaire", "ring", ring, why));
    CHECK(ring.hasBand && std::fabs(2 * ring.innerRadius - 17.35) < 0.05);
    int gems = 0;
    for (const jw::Part& p : ring.parts)
        if (p.role == "gem")
            if (auto g = dn::gemOf(*p.geometry)) {
                ++gems;
                CHECK(g->spec.cut == dn::GemCut::Round && std::fabs(g->spec.width - 6.5) < 1e-9);
                CHECK(g->frame.origin.z > ring.innerRadius + 1.6);  // on the top, standing up
                CHECK(g->frame.zaxis.z > 0.999);
            }
    CHECK(gems == 1);
    // The pendant: a 20 mm frame and a bail above it.
    jw::Piece pend;
    CHECK(jw::buildId("pierced", "pendant", pend, why));
    bool bail = false;
    for (const jw::Part& p : pend.parts) {
        if (p.role == "plate") {
            const ON_BoundingBox bb = dn::tightBoxIn({p.geometry.get()}, ON_Plane::World_xy);
            CHECK(std::fabs(bb.Diagonal().y - 20) < 0.3);
        }
        bail = bail || p.role == "bail";
    }
    CHECK(bail);
    // The earrings: a pair, 12 mm each, with posts.
    jw::Piece ear;
    CHECK(jw::buildId("repousse", "earrings", ear, why));
    CHECK(ear.units.size() == 2);
    int posts = 0;
    for (const jw::Part& p : ear.parts) {
        posts += p.role == "post";
        if (p.role == "plate") {
            const double h = dn::tightBoxIn({p.geometry.get()}, ON_Plane::World_xy).Diagonal().y;
            CHECK(h < 12.1 && h > 10);
        }
    }
    CHECK(posts == 2);
    // The bangle: 60 mm inside.
    jw::Piece bangle;
    CHECK(jw::buildId("bangle", "bangle", bangle, why));
    CHECK(std::fabs(2 * bangle.innerRadius - 60) < 1e-6);
    // A type is shown on its own piece only.
    jw::Piece no;
    CHECK(!jw::buildId("halo", "pendant", no, why) && why.find("ring") != std::string::npos);
    CHECK(jw::piecesOf(resolved("art-deco")).size() == 4);
}

TEST(jewelry66a_entries_pass_their_own_criteria)
{
    int passed = 0, total = 0;
    for (const std::string& id : jw::library().libraryIds()) {
        const Json st = resolved(id);
        for (const std::string& piece : jw::piecesOf(st)) {
            jw::Piece p;
            std::string why;
            CHECK(jw::build(st, piece, p, why));
            const dn::form::FitResult f = jf::fit(p, st);
            passed += f.passed;
            total += f.total();
            if (f.passed != f.total()) std::printf("  %s on %s: %s\n", id.c_str(), piece.c_str(), f.text().c_str());
            for (const std::string& n : p.notes) std::printf("  %s on %s: note: %s\n", id.c_str(), piece.c_str(), n.c_str());
        }
    }
    std::printf("  own criteria: %d of %d pass\n", passed, total);
    CHECK(total > 0 && passed == total);
}

TEST(jewelry66a_close_relatives_fail_each_others_criteria)
{
    // No look-alikes: on every piece, each entry's criteria miss at least one on each other member of its group.
    int pairs = 0, apart = 0;
    for (const std::string& g : jw::groups()) {
        const std::vector<std::string> members = jw::groupMembers(g);
        for (const std::string& a : members)
            for (const std::string& b : members) {
                if (a == b) continue;
                const Json sa = resolved(a), sb = resolved(b);
                for (const std::string& piece : jw::piecesOf(sb)) {
                    jw::Piece p;
                    std::string why;
                    if (!jw::build(sb, piece, p, why)) continue;
                    const dn::form::FitResult f = jf::fit(p, sa);
                    ++pairs;
                    if (f.passed < f.total()) ++apart;
                    else std::printf("  %s's criteria all pass on %s (%s)\n", a.c_str(), b.c_str(), piece.c_str());
                }
            }
    }
    std::printf("  close relatives told apart by the criteria: %d of %d\n", apart, pairs);
    CHECK(pairs > 0 && apart == pairs);
}

TEST(jewelry66a_measures_tell_the_signatures)
{
    // A few numbers that make the styles what they are, on the ring.
    std::string why;
    auto on = [&](const char* id, const char* piece = "ring") {
        jw::Piece p;
        jw::buildId(id, piece, p, why);
        return measured(p);
    };
    const auto deco = on("art-deco"), edw = on("edwardian"), retro = on("retro"), fil = on("filigree"), gran = on("granulation"), rep = on("repousse");
    CHECK(deco.at("tiers") >= 3 && edw.at("tiers") < 3);
    CHECK(deco.at("straight_share") > 0.5 && retro.at("straight_share") < 0.4);
    CHECK(edw.at("open_share") > deco.at("open_share"));
    CHECK(retro.at("depth") > 2 && edw.at("depth") < 1.6);
    CHECK(fil.at("wire_share") > 0.4 && gran.at("wire_share") < 0.05);
    CHECK(gran.at("bead_share") > 0.2 && rep.at("bead_share") < 0.02);
    CHECK(rep.at("relief_share") > 0.3 && gran.at("relief_share") < 0.05);
    const auto halo = on("halo"), sol = on("solitaire"), three = on("three-stone"), et = on("eternity");
    CHECK(halo.at("halo_stones") >= 10 && sol.at("halo_stones") == 0);
    CHECK(halo.at("halo_ratio") < 0.25);
    CHECK(sol.at("centre_rise") >= 0.4);
    CHECK(three.at("side_stones") == 2);
    CHECK(et.at("band_cover") > 0.6 && sol.at("band_cover") < 0.15);
    const auto drop = on("drop", "earrings"), stud = on("stud", "earrings");
    CHECK(drop.at("front_ratio") > 2 && stud.at("front_ratio") < 1.4);
    CHECK(stud.at("units") == 2);
}

TEST(jewelry66a_weights)
{
    std::string why;
    jw::Piece p;
    CHECK(jw::buildId("solitaire", "ring", p, why));
    const jw::Weights w = jw::weights(p);
    CHECK(w.gems == 1);
    CHECK(std::fabs(w.carats - dn::gemCarats(dn::standardGem(dn::GemCut::Round, 6.5))) < 1e-6);
    CHECK(w.carats > 0.9 && w.carats < 1.2);
    CHECK(w.grams > 1 && w.grams < 10);  // a slim platinum band and its head
    CHECK(w.metalName.find("Platinum") != std::string::npos || w.metalName.find("Pt") != std::string::npos);
}

TEST(jewelry66a_command_and_check_style_fit)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryStyle", "Style=halo");
    CHECK(!run.active());
    CHECK(said.find("4 of 4") != std::string::npos || said.find("pass") != std::string::npos);
    CHECK(said.find(" ct") != std::string::npos && said.find(" g of ") != std::string::npos);
    int gems = 0, named = 0;
    std::vector<dn::ObjectId> ids;
    for (const dn::Object& o : doc.objects()) {
        ids.push_back(o.id);
        gems += dn::gemOf(*o.geometry).has_value();
        named += o.name.rfind("Jewel / halo / ", 0) == 0;
    }
    CHECK(gems > 10 && named == int(doc.objects().size()));
    // Read back as one piece: the criteria pass, one row.
    dn::CheckRequest q;
    q.checks = {"style_fit"};
    q.style = "halo";
    q.styleKind = "jewelry";
    q.ids = ids;
    dn::Info a = dn::runChecks(doc, q);
    const dn::Info* rows = a.get("results");
    CHECK(rows && rows->list.size() == 1);
    if (rows && rows->list.size() == 1) {
        CHECK(rows->list[0].get("kind")->text == "jewelry");
        CHECK(rows->list[0].get("passed")->number == rows->list[0].get("of")->number);
    }
    // Another type's criteria on it miss, and say by how much.
    q.style = "solitaire";
    a = dn::runChecks(doc, q);
    rows = a.get("results");
    CHECK(rows && rows->list.size() == 1 && rows->list[0].get("passed")->number < rows->list[0].get("of")->number);
    CHECK(rows && rows->list[0].get("summary")->text.find("halo_stones") == std::string::npos);
    CHECK(rows && rows->list[0].get("summary")->text.find("stone_count") != std::string::npos);
    // On a ring circle of the user's: a US 9 circle (18.95 mm) in another plane; the band's inside follows it.
    dn::Document d2;
    dn::CommandRunner r2(d2);
    std::string said2;
    r2.onMessage([&](const std::string& s) { said2 += s + "\n"; });
    const ON_Plane pl(ON_3dPoint(50, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis);  // top +y, finger along z
    const dn::ObjectId circle = d2.add(ON_ArcCurve(ON_Circle(pl, 0.5 * 18.95)));
    d2.setSelection({circle});
    r2.start("JewelryStyle", "Style=solitaire Piece=Ring");
    CHECK(said2.find("selected ring circle") != std::string::npos);
    bool stoneUp = false;
    for (const dn::Object& o : d2.objects())
        if (auto g = dn::gemOf(*o.geometry)) stoneUp = g->frame.origin.y > 0.5 * 18.95 + 1 && std::fabs(g->frame.origin.x - 50) < 1e-6 && g->frame.zaxis.y > 0.999;
    CHECK(stoneUp);
    // List and Describe.
    said.clear();
    run.start("JewelryStyle", "List");
    CHECK(said.find("periods") != std::string::npos && said.find("Filigree") != std::string::npos);
}

TEST(jewelry66a_previews_fresh)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(DNURBS_SOURCE_DIR) / "data" / "jewelry_styles" / "previews";
    const std::vector<std::string> ids = pv::previewIds();
    CHECK(ids.size() >= 20);
    int stale = 0, missing = 0;
    std::set<std::string> want(ids.begin(), ids.end());
    for (const std::string& id : ids) {
        std::ifstream f(dir / (id + ".json"));
        if (!f || !fs::exists(dir / (id + ".png"))) {
            ++missing;
            if (missing <= 5) std::printf("  %s: no ready-made picture (re-run tools/jewelry_styles/make_previews.py)\n", id.c_str());
            continue;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        pv::Meta m;
        std::string why;
        CHECK(pv::readMeta(ss.str(), m, why));
        if (m.hash != pv::entryHash(id)) {
            ++stale;
            if (stale <= 5) std::printf("  %s: its picture is older than the entry (re-run tools/jewelry_styles/make_previews.py)\n", id.c_str());
        }
        CHECK(m.id == id && !m.pieces.empty());
    }
    CHECK(missing == 0);
    CHECK(stale == 0);
    if (fs::exists(dir))
        for (const auto& e : fs::directory_iterator(dir)) {
            const std::string stem = e.path().stem().string();
            if (!want.count(stem)) std::printf("  %s: a picture of no entry\n", e.path().filename().string().c_str());
            CHECK(want.count(stem) == 1);
        }
}

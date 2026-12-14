// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66G (docs/commands/batch66_jewelry_language.md "66G"): jewelry for AI. The whole style library (45 entries) is
// the one describe_style, find_styles and check style_fit kind=jewelry see; hand-fabricated styles keep their drawn fine
// wires and thin sheet and are checked for hand work (casting when asked); one sentence (Chinese or English) is read into
// a JewelryPiece line, built, and checked; the guide's jewelry topic.
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryIntent.h"
#include "core/JewelryPiece.h"
#include "core/JewelryReady.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"
#include "core/ModelCheck.h"
#include "core/ModelingGuide.h"
#include "testing.h"

namespace jw = dn::jewelry;
namespace jp = dn::jewelry::piece;
namespace jr = dn::jewelry::ready;
namespace ji = dn::jewelry::intent;
using Json = dn::json::Value;

namespace {

// The hand-fabricated entries this card marks (about.fabrication "hand"; children of filigree, granulation, repousse and
// kundan inherit it, written again on each).
const std::set<std::string> kHand = {"filigree",     "cn-fine-filigree", "cn-filigree-inlay", "granulation", "etruscan-revival", "edwardian",
                                     "georgian",     "andean-sheet-gold", "pierced",          "kundan",      "polki",            "cn-kingfisher",
                                     "repousse",     "cn-chasing",       "mokume-gane",       "calder",      "lalique"};

std::string fab(const std::string& id)
{
    Json st;
    std::string why;
    return jw::styleLibrary().resolve(id, st, why) ? jw::fabricationOf(st) : std::string("?");
}

// The thinnest round wire among a piece's parts of these roles (its bounding box's least side, a rough diameter).
double thinnest(const jw::Piece& p, const std::set<std::string>& roles)
{
    double least = 1e9;
    for (const jw::Part& part : p.parts) {
        if (!roles.count(part.role) || !part.geometry) continue;
        const ON_BoundingBox bb = part.geometry->BoundingBox();
        const ON_3dVector d = bb.Diagonal();
        least = std::min(least, std::min({d.x, d.y, d.z}));
    }
    return least;
}

}  // namespace

TEST(jewel66g_whole_library_seen_by_ai)
{
    const dn::style::Library* lib = dn::style::libraryOf("jewelry");
    CHECK(lib == &jw::styleLibrary());
    if (!lib) return;
    CHECK(lib->libraryIds().size() == 45);
    // describe_style: a card 66D entry, with its parent's layers under it.
    Json st;
    std::string why;
    CHECK(lib->resolve("georgian", st, why));
    const std::string d = lib->describe(st);
    CHECK(d.find("Georgian") != std::string::npos && d.find("collets") != std::string::npos);
    CHECK(lib->resolve("lalique", st, why) && lib->describe(st).find("art-nouveau") != std::string::npos);
    // find_styles: words reach this card's entries.
    auto found = [&](const std::string& words, const std::string& id) {
        for (const auto& f : lib->find(words, {}, {}, {}, 5))
            if (f.id == id) return true;
        return false;
    };
    CHECK(found("mokume", "mokume-gane"));
    CHECK(found("wood grain metal", "mokume-gane"));
    CHECK(found("花丝镶嵌", "cn-filigree-inlay"));
    CHECK(found("kundan", "kundan"));
    CHECK(found("plique-a-jour enamel", "lalique"));
    // The three pairs the blind test mixed up: each summary now says how to tell them at a glance, by its own name.
    for (const auto& [a, b] : std::vector<std::pair<const char*, const char*>>{
             {"georgian", "victorian"}, {"cn-gold-silver-inlay", "inlay"}, {"lalique", "art-nouveau"}}) {
        for (const char* id : {a, b}) {
            CHECK(lib->resolve(id, st, why));
            const std::string sum = dn::style::text(st, "about", "summary"), zh = dn::style::text(st, "about", "summary_zh");
            const bool cue = sum.find("At a glance") != std::string::npos && zh.find("一眼认") != std::string::npos;
            if (!cue) std::printf("  %s: no at-a-glance cue\n", id);
            CHECK(cue);
        }
    }
    // check style_fit kind=jewelry with a card 66D style, on what JewelryStyle built.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryStyle", "Style=mokume-gane Piece=Pendant");
    CHECK(!run.active() && doc.objects().size() > 2);
    dn::CheckRequest q;
    q.checks = {"style_fit"};
    q.style = "mokume-gane";
    q.styleKind = "jewelry";
    for (const dn::Object& o : doc.objects()) q.ids.push_back(o.id);
    const dn::Info a = dn::runChecks(doc, q);
    const dn::Info* rows = a.get("results");
    CHECK(rows && rows->list.size() == 1);
    if (rows && rows->list.size() == 1) {
        CHECK(rows->list[0].get("kind")->text == "jewelry");
        CHECK(rows->list[0].get("passed")->number == rows->list[0].get("of")->number);
    }
    // And as a JewelryPiece's style.
    jp::Params prm;
    prm.type = "stud";
    prm.style = "georgian";
    jp::Built b;
    CHECK(jp::build(prm, b, why));
    CHECK(b.params.style == "georgian" && b.piece.fabrication == "hand");
}

TEST(jewel66g_fabrication_marked_and_kept)
{
    // Every entry has a fabrication; the hand ones are the ones listed, the types and the cast styles cast.
    int hand = 0;
    for (const std::string& id : jw::styleIds()) {
        const std::string f = fab(id);
        CHECK(f == "cast" || f == "hand");
        const bool want = kHand.count(id) > 0;
        if ((f == "hand") != want) std::printf("  %s: %s\n", id.c_str(), f.c_str());
        CHECK((f == "hand") == want);
        hand += f == "hand";
        if (jw::kindOfEntry(id) == "type") CHECK(f == "cast");
    }
    CHECK(hand == int(kHand.size()));
    for (const char* cast : {"belperron", "grima", "akan-cast-gold", "art-deco", "brutalist", "organic"}) CHECK(fab(cast) == "cast");
    // The hand process: thinner wire and sheet than casting's, no sprues; found by its names.
    const jr::Standard* h = jr::standard("hand");
    const jr::Standard* c = jr::standard("casting");
    CHECK(h && c);
    if (!h || !c) return;
    CHECK(h->minWire < c->minWire && h->minWall < c->minWall && h->minBead < c->minBead && !h->casts());
    CHECK(jr::standard("手工") == h && jr::standard("bench") == h && jr::standard("handmade") == h);
    // Filigree keeps its drawn fine wire (0.34, 66A's) and fine filigree its 0.22; a cast style keeps casting's floor.
    jw::Piece fil, fine, cast;
    std::string why;
    CHECK(jw::buildId("filigree", "pendant", fil, why));
    CHECK(jw::buildId("cn-fine-filigree", "pendant", fine, why));
    CHECK(fil.fabrication == "hand" && fine.fabrication == "hand");
    const double fw = thinnest(fil, {"wire"}), ffw = thinnest(fine, {"wire"});
    std::printf("  filigree wire %.3f, fine filigree wire %.3f\n", fw, ffw);
    CHECK(fw < 0.45 && fw > 0.2);
    CHECK(ffw < 0.35 && ffw > 0.1);
    CHECK(jw::buildId("schlumberger", "pendant", cast, why) && cast.fabrication == "cast");
    // The check: hand work by default (it says so), casting when asked.
    jr::Report r;
    jr::Options o;
    CHECK(jr::check(fine, o, r, why));
    std::printf("  fine filigree: %s\n", r.summary().c_str());
    CHECK(r.standard.id == "hand" && r.summary().rfind("Hand-fabricated", 0) == 0 && r.fabrication == "hand");
    bool said = false;
    for (const auto& it : r.items) said = said || (it.check == "fabrication" && it.text.find("hand-fabricated") != std::string::npos);
    CHECK(said);
    CHECK(r.ready());
    CHECK(r.sprues.empty());
    o.process = "casting";
    jr::Report rc;
    CHECK(jr::check(fine, o, rc, why));
    CHECK(rc.standard.id == "casting" && !rc.ready());  // its 0.22 wire does not cast
    // The structural fixes stay for hand work: nothing floats free, every claw reaches its stone.
    for (const auto& it : r.items) CHECK(!(it.level == "fail" && (it.check == "connected" || it.check == "grip")));
    // A hand piece put in a document carries it, and the document check reads it back.
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("JewelryStyle", "Style=filigree Piece=Pendant");
    CHECK(!run.active());
    dn::CheckRequest q;
    q.checks = {"jewelry_ready"};
    for (const dn::Object& ob : doc.objects()) q.ids.push_back(ob.id);
    const dn::Info a = dn::runChecks(doc, q);
    const dn::Info* rows = a.get("results");
    bool piece = false;
    if (rows)
        for (const dn::Info& row : rows->list)
            if (const dn::Info* it = row.get("item"); it && it->text == "piece") {
                piece = true;
                CHECK(row.get("process")->text == "hand" && row.get("fabrication")->text == "hand");
            }
    CHECK(piece);
}

TEST(jewel66g_sentence_read)
{
    struct Case {
        const char* say;
        const char* type;
        const char* style;
        const char* metal;
        double carats, centre;  // centre: mm said (0: from carats or not said)
        const char* size;
    };
    const std::vector<Case> cases = {
        {"an Art Deco three-stone ring, 1 ct centre, platinum", "three-stone", "art-deco", "Pt950", 1, 0, ""},
        {"装饰艺术风格的三石戒，主石 1 克拉，铂金", "three-stone", "art-deco", "Pt950", 1, 0, ""},
        {"a Victorian halo ring with a 1.5 carat oval, 18k white gold, size 6", "halo", "victorian", "18KW", 1.5, 0, "US:6"},
        {"花丝耳钉，18K黄金", "stud", "filigree", "18KY", 0, 0, ""},
        {"维多利亚风格的光环戒，半克拉，玫瑰金，港码 13", "halo", "victorian", "18KR", 0.5, 0, "HK:13"},
        {"a mokume-gane signet ring in sterling silver, EU 56", "signet", "mokume-gane", "Ag925", 0, 0, "EU:56"},
        {"Georgian drop earrings", "drop", "georgian", "", 0, 0, ""},
        {"a solitaire, 7 mm round, 14k yellow gold, US 7.5", "solitaire", "", "14KY", 0, 7, "US:7.5"},
        {"中国金银错手镯", "bangle", "cn-gold-silver-inlay", "", 0, 0, ""},
        {"累丝吊坠，足金", "bezel-pendant", "cn-fine-filigree", "24K", 0, 0, ""},
        {"an Edwardian ring", "solitaire", "edwardian", "", 0, 0, ""},
        {"群镶戒指，白金，12号", "cluster", "", "Pt950", 0, 0, "CN:12"},
        {"a tennis bracelet in the style of Templier", "tennis", "templier", "", 0, 0, ""},
        {"Lalique-style pendant with a pear stone", "bezel-pendant", "lalique", "", 0, 0, ""},
    };
    for (const Case& c : cases) {
        const ji::Parsed p = ji::parse(c.say);
        const std::string metal = p.params.values.count("metal") ? p.params.values.at("metal") : "";
        const std::string size = p.params.values.count("ring_size") ? p.params.values.at("ring_size") : "";
        const bool ok = p.ok() && p.params.type == c.type && p.params.style == c.style && metal == c.metal && std::abs(p.carats - c.carats) < 1e-9 &&
                        size == c.size && (c.centre <= 0 || std::abs(p.centreMm - c.centre) < 1e-9);
        if (!ok)
            std::printf("  \"%s\": type %s style %s metal %s ct %.2f mm %.2f size %s (%s)\n", c.say, p.params.type.c_str(), p.params.style.c_str(), metal.c_str(),
                        p.carats, p.centreMm, size.c_str(), p.why.c_str());
        CHECK(ok);
    }
    // 1 ct round: about 6.4 mm (batch 18's proportions); the line and what was assumed.
    const ji::Parsed p = ji::parse("an Art Deco three-stone ring, 1 ct centre, platinum");
    CHECK(p.centreMm > 6.2 && p.centreMm < 6.6);
    CHECK(p.command().rfind("JewelryPiece Type=three-stone Style=art-deco", 0) == 0 && p.command().find("Metal=Pt950") != std::string::npos);
    bool sizeAssumed = false;
    for (const auto& a : p.assumed) sizeAssumed = sizeAssumed || a.find("ring size") != std::string::npos;
    CHECK(sizeAssumed);
    CHECK(p.summary().find("Three-stone") != std::string::npos && p.summary().find("Art Deco") != std::string::npos);
    // Pear said: the cut goes to a type that has one.
    CHECK(ji::parse("Lalique-style pendant with a pear stone").params.values.at("cut") == "Pear");
    // Things the type has no place for are said, not dropped silently; nothing said: a ring, said as assumed.
    const ji::Parsed band = ji::parse("a plain wedding band, 1 ct, platinum");
    CHECK(band.params.type == "plain-band" && !band.unused.empty() && !band.params.values.count("centre"));
    const ji::Parsed none = ji::parse("something nice");
    CHECK(none.ok() && none.params.type == "solitaire" && !none.assumed.empty());
    // Given by name wins; a wrong name is refused with the list to pick from.
    ji::Given g;
    g.type = "halo";
    g.metal = "18KW";
    const ji::Parsed gp = ji::parse("an Art Deco three-stone ring", g);
    CHECK(gp.params.type == "halo" && gp.params.values.at("metal") == "18KW" && gp.params.style == "art-deco");
    g = {};
    g.style = "no-such-style";
    CHECK(!ji::parse("a ring", g).ok());
    CHECK(!ji::parse("a ring, size 99").ok());
    // Carats to width round trip.
    const double w = ji::widthForCarats(dn::GemCut::Round, 1.0);
    CHECK(std::abs(dn::gemCarats(dn::standardGem(dn::GemCut::Round, w)) - 1.0) < 1e-3);
}

TEST(jewel66g_sentence_built_and_checked)
{
    // The two sentences of the card, built as the intent does (its JewelryPiece line in a document) and checked.
    for (const char* say : {"an Art Deco three-stone ring, 1 ct centre, platinum", "装饰艺术风格的三石戒，主石 1 克拉，铂金", "花丝耳钉，18K黄金"}) {
        const ji::Parsed p = ji::parse(say);
        CHECK(p.ok());
        dn::Document doc;
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& s) { said += s + "\n"; });
        const std::string line = p.command();
        const size_t sp = line.find(' ');
        run.start(line.substr(0, sp), line.substr(sp + 1));
        CHECK(!run.active());
        CHECK(doc.objects().size() > 5);
        dn::CheckRequest q;
        q.checks = {"jewelry_ready"};
        for (const dn::Object& o : doc.objects()) q.ids.push_back(o.id);
        const dn::Info a = dn::runChecks(doc, q);
        const dn::Info* rows = a.get("results");
        std::string summary;
        if (rows)
            for (const dn::Info& row : rows->list)
                if (const dn::Info* it = row.get("item"); it && it->text == "piece") summary = row.get("summary")->text;
        std::printf("  %s\n    %s\n    %s\n", say, p.summary().c_str(), summary.c_str());
        CHECK(!summary.empty());
        CHECK(summary.find(p.fabrication == "hand" ? "Hand-fabricated" : "Lost-wax casting") == 0);
        // Weighed in its own metal (read back from the parts: Platinum 950, not 18K yellow).
        if (p.params.values.at("metal") == "Pt950") CHECK(summary.find("Platinum 950") != std::string::npos);
        if (p.fabrication == "hand") CHECK(summary.find(", ready") != std::string::npos || summary.find(": ready") != std::string::npos);
    }
}

TEST(jewel66g_guide_topic)
{
    const auto* t = dn::findGuideTopic("jewelry");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    for (const char* w : {"intent op=jewelry", "describe_style kind=jewelry", "check style_fit kind=jewelry", "check ids=", "jewelry_ready",
                          "Relations", "Masses", "Details", "JewelryPiece", "hand-fabricated", "reference_image", "find_styles kind=jewelry"}) {
        const bool has = text.find(w) != std::string::npos;
        if (!has) std::printf("  jewelry guide: no '%s'\n", w);
        CHECK(has);
    }
}

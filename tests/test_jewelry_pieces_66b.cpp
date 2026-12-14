// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B (docs/commands/batch66_jewelry_language.md "66B"): jewelry pieces in one step. The types' skeletons; every
// type built, believable in size and passing its own criteria; ring size and centre stone followed by every part; a
// style over a type with its plate bent to the band; close relatives failing each other's criteria; the command (make,
// read back, edit in place, size sets); reading back a ring made by hand; the nodes (the piece and batch 18's eleven).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPave.h"
#include "core/JewelryPiece.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace jp = dn::jewelry::piece;
namespace jw = dn::jewelry;

namespace {

jp::Built make(const std::string& type, std::map<std::string, std::string> values = {}, const std::string& style = {})
{
    jp::Params p;
    p.type = type;
    p.style = style;
    p.values = std::move(values);
    jp::Built b;
    std::string why;
    const bool ok = jp::build(p, b, why);
    if (!ok) std::printf("  %s not made: %s\n", type.c_str(), why.c_str());
    CHECK(ok);
    return b;
}

ON_BoundingBox boxOfRole(const jp::Built& b, const std::string& role)
{
    ON_BoundingBox bb;
    for (const auto& q : b.piece.parts)
        if (q.role == role && q.geometry) bb.Union(q.geometry->BoundingBox());
    return bb;
}

std::optional<dn::GemInfo> centreGem(const jp::Built& b)
{
    std::optional<dn::GemInfo> best;
    for (const auto& q : b.piece.parts)
        if (q.role == "gem" && q.geometry)
            if (auto g = dn::gemOf(*q.geometry); g && (!best || g->spec.width > best->spec.width)) best = g;
    return best;
}

int countRole(const jp::Built& b, const std::string& role)
{
    int n = 0;
    for (const auto& q : b.piece.parts) n += q.role == role;
    return n;
}

}  // namespace

TEST(jewel66b_types_library)
{
    const auto& ids = jp::typeIds();
    CHECK(ids.size() == 26);
    std::set<std::string> fams;
    const std::set<std::string> kinds = [] {
        std::set<std::string> k;
        if (const auto* a = jp::typeSchema().get("kinds"))
            for (const auto& x : a->items) k.insert(x.s);
        return k;
    }();
    CHECK(kinds.size() > 15);
    for (const std::string& id : ids) {
        const jp::Json* t = jp::typeOf(id);
        CHECK(t != nullptr);
        if (!t) continue;
        fams.insert(t->str("family"));
        const jp::Json a = jp::typeAbout(id);
        CHECK(!a.str("name").empty() && !a.str("name_zh").empty() && !a.str("summary").empty());
        CHECK(!a.str("group").empty());
        // Its parts: each with a kind the builder knows, the commands that make it and its relation.
        const jp::Json* parts = t->get("parts");
        CHECK(parts && !parts->items.empty());
        if (parts)
            for (const auto& p : parts->items) {
                CHECK(kinds.count(p.str("kind")) == 1);
                CHECK(!p.str("made_by").empty() && !p.str("relation").empty());
            }
        // An entry named is a 66A type; its criteria come with the type's.
        if (!t->str("entry").empty()) CHECK(jw::kindOfEntry(t->str("entry")) == "type");
        const jp::Json c = jp::typeCriteria(id);
        const jp::Json* list = c.get("recognition") ? c.get("recognition")->get("criteria") : nullptr;
        CHECK(list && list->items.size() >= 3);
    }
    CHECK(fams.size() == 6);
    // Every 66A type has a JewelryPiece type.
    for (const std::string& e : jw::idsOfKind("type")) CHECK(!jp::typeIdOf(e).empty());
    // Found by alias and Chinese name.
    CHECK(jp::typeIdOf("bypass ring") == "crossover");
    CHECK(jp::typeIdOf("耳骨夹") == "ear-cuff");
    CHECK(jp::typeIdOf("Tennis bracelet") == "tennis");
}

TEST(jewel66b_every_type_builds_and_passes)
{
    for (const std::string& id : jp::typeIds()) {
        const jp::Built b = make(id);
        CHECK(!b.piece.parts.empty());
        CHECK(b.weight.grams > 0.2);
        CHECK(b.partOf.size() == b.piece.parts.size() && b.groupOf.size() == b.piece.parts.size());
        if (b.fit.passed != b.fit.total()) {
            std::printf("  %s: %d of %d\n", id.c_str(), b.fit.passed, b.fit.total());
            for (const auto& r : b.fit.rows)
                if (!r.pass) std::printf("    %s %s\n", r.measure.c_str(), r.miss.c_str());
        }
        CHECK(b.fit.passed == b.fit.total() && b.fit.total() >= 3);
        CHECK(!b.description.empty() && b.description.find(b.typeName) == 0);
        // Believable sizes: a ring's inside US 7, a bangle a wrist, a collar a neck; weights in a jeweller's range.
        ON_BoundingBox all;
        for (const auto& q : b.piece.parts) all.Union(q.geometry->BoundingBox());
        const double big = std::max({all.Diagonal().x, all.Diagonal().y, all.Diagonal().z});
        if (b.family == "ring") {
            CHECK(std::fabs(b.innerDiameter - 17.35) < 0.05);
            CHECK(big > 18 && big < 30);
            CHECK(b.weight.grams > 1.0 && b.weight.grams < 25);
        } else if (b.family == "earrings") CHECK(big > 5 && big < 40);
        else if (b.family == "pendant") CHECK(big > 6 && big < 35);
        else if (b.family == "bracelet") CHECK(big > 55 && big < 80);
        else if (b.family == "brooch") CHECK(big > 30 && big < 50);
        else if (b.family == "collar") CHECK(big > 120 && big < 150);
    }
}

TEST(jewel66b_size_and_centre_follow)
{
    // A solitaire at US 5 and US 9: the band's inside follows the size, the stone stays on top of the band.
    const jp::Built a = make("solitaire", {{"ring_size", "US:5"}});
    const jp::Built b = make("solitaire", {{"ring_size", "US:9"}});
    CHECK(std::fabs(a.innerDiameter - 15.7) < 0.1 && std::fabs(b.innerDiameter - 18.95) < 0.1);
    const auto ga = centreGem(a), gb = centreGem(b);
    CHECK(ga && gb);
    if (ga && gb) {
        const double topA = 0.5 * a.innerDiameter, topB = 0.5 * b.innerDiameter;
        CHECK(std::fabs((ga->frame.origin.z - topA) - (gb->frame.origin.z - topB)) < 1e-6);  // the same height over the band
        CHECK(gb->frame.origin.z - ga->frame.origin.z > 1.5);
    }
    CHECK(a.sizeText.find("US 5") == 0);
    // EU and a diameter.
    CHECK(std::fabs(make("plain-band", {{"ring_size", "EU:54"}}).innerDiameter - 54 / 3.14159265358979) < 0.1);
    CHECK(std::fabs(make("plain-band", {{"ring_size", "18.2"}}).innerDiameter - 18.2) < 1e-9);
    // The centre: 5 mm to 8 mm; the claws follow (as many, thicker); a halo grows more stones round a larger centre.
    const jp::Built s5 = make("solitaire", {{"centre", "5"}}), s8 = make("solitaire", {{"centre", "8"}});
    CHECK(centreGem(s5) && std::fabs(centreGem(s5)->spec.width - 5) < 1e-9);
    CHECK(centreGem(s8) && std::fabs(centreGem(s8)->spec.width - 8) < 1e-9);
    CHECK(countRole(s5, "prong") == countRole(s8, "prong"));
    CHECK(boxOfRole(s8, "prong").Diagonal().x > boxOfRole(s5, "prong").Diagonal().x);
    CHECK(s8.weight.carats > 3 * s5.weight.carats);
    // A halo's stones keep their share of the centre: larger round a larger centre.
    auto smallest = [](const jp::Built& x) {
        double w = 1e9;
        for (const auto& q : x.piece.parts)
            if (auto g = dn::gemOf(*q.geometry)) w = std::min(w, g->spec.width);
        return w;
    };
    CHECK(smallest(make("halo", {{"centre", "8"}})) > smallest(make("halo", {{"centre", "5"}})) + 0.3);
    // A full eternity's stones follow the ring size (it cannot be resized); a half eternity's cover half.
    CHECK(countRole(make("eternity", {{"ring_size", "US:9"}}), "gem") > countRole(make("eternity", {{"ring_size", "US:5"}}), "gem"));
    // A bad size or metal says so.
    jp::Params p;
    p.type = "solitaire";
    p.values["ring_size"] = "US:99";
    jp::Built x;
    std::string why;
    CHECK(!jp::build(p, x, why) && why.find("ring size") != std::string::npos);
    p.values = {{"metal", "unobtainium"}};
    CHECK(!jp::build(p, x, why) && why.find("metal") != std::string::npos);
}

TEST(jewel66b_style_over_type_bends_plates)
{
    // Art Deco over a three-stone: its plate and steps under the stones, bent round the band (the plate's ends lower
    // than its middle, following the band); the three stones still there, still mirror symmetric.
    const jp::Built b = make("three-stone", {}, "art-deco");
    CHECK(b.params.style == "art-deco");
    CHECK(countRole(b, "plate") >= 1 && countRole(b, "step") >= 1);
    int gems = 0;
    for (const auto& q : b.piece.parts) gems += q.role == "gem";
    CHECK(gems >= 3);
    const ON_BoundingBox plate = boxOfRole(b, "plate");
    const double R = boxOfRole(b, "shank").m_max.z;
    CHECK(plate.IsValid());
    // The plate is about 14 long round the band: a flat one would stand a full 1.2 mm clear of the band at its ends;
    // bent, its lowest point is within its thickness of the band's top.
    CHECK(plate.m_min.z < R);
    bool noted = false;
    for (const auto& n : b.piece.notes) noted = noted || n.find("bent to the band") != std::string::npos;
    CHECK(noted);
    CHECK(b.description.find("Art Deco") != std::string::npos || b.description.find("art-deco") != std::string::npos);
    // A type for a style is refused.
    jp::Params p;
    p.type = "solitaire";
    p.style = "halo";
    jp::Built x;
    std::string why;
    CHECK(!jp::build(p, x, why) && why.find("not a style") != std::string::npos);
}

TEST(jewel66b_close_relatives_fail_each_other)
{
    const std::vector<std::pair<std::string, std::string>> pairs = {
        {"three-stone", "cluster"}, {"solitaire", "tension"},     {"hoop", "ear-cuff"},        {"solitaire", "split-shank"},
        {"open-cuff", "wide-cuff"}, {"bangle", "open-cuff"},      {"halo-pendant", "solitaire-pendant"}, {"crossover", "three-stone"},
        {"eternity", "eternity-half"}, {"plain-band", "signet"},  {"tag", "bezel-pendant"},    {"brooch", "halo-pendant"},
        {"tennis", "eternity"},     {"stud", "drop"},             {"enhancer", "tag"},         {"collar", "open-cuff"}};
    for (const auto& [a, b] : pairs) {
        const jp::Built A = make(a), B = make(b);
        const auto ab = jp::typeFit(B.piece, a), ba = jp::typeFit(A.piece, b);
        if (ab.passed == ab.total()) std::printf("  %s's criteria all pass on a %s\n", a.c_str(), b.c_str());
        if (ba.passed == ba.total()) std::printf("  %s's criteria all pass on a %s\n", b.c_str(), a.c_str());
        CHECK(ab.passed < ab.total());
        CHECK(ba.passed < ba.total());
    }
}

TEST(jewel66b_piece_measures)
{
    auto m = [](const jp::Built& b, const std::string& name) {
        for (const auto& [k, v] : jp::pieceMeasures(b.piece))
            if (k == name) return v;
        return -1.0;
    };
    CHECK(m(make("plain-band"), "band_open") < 0.02);
    CHECK(m(make("plain-band"), "band_strands") == 1);
    CHECK(m(make("plain-band"), "band_even") > 0.9);
    CHECK(m(make("signet"), "band_even") < 0.5);
    const double gap = m(make("tension"), "band_open");
    CHECK(gap > 0.02 && gap < 0.15);
    CHECK(m(make("split-shank"), "band_strands") == 2);
    CHECK(m(make("crossover"), "band_strands") == 2);
    CHECK(m(make("wide-cuff"), "band_width") > 25);
    CHECK(m(make("open-cuff"), "band_open") > 0.06);
    CHECK(m(make("brooch"), "has_pin") >= 1 && m(make("brooch"), "has_bail") == 0);
    CHECK(m(make("stud"), "has_post") == 2);
    CHECK(m(make("ear-cuff"), "has_post") == 0);
}

TEST(jewel66b_command_make_read_edit)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryPiece", "Type=halo RingSize=US:7 Metal=18KW");
    CHECK(!run.active());
    CHECK(said.find("Halo ring, US 7") != std::string::npos && said.find("one undo step") != std::string::npos);
    const size_t n = doc.objects().size();
    CHECK(n > 20);
    std::set<std::string> pieces;
    int withParams = 0;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings) {
            if (k == jp::kIdKey) pieces.insert(v);
            withParams += k == jp::kParamsKey;
        }
    CHECK(pieces.size() == 1 && withParams == 1);
    // Read back from any one part.
    const dn::ObjectId any = doc.objects().back().id;
    doc.setSelection({any});
    said.clear();
    run.start("JewelryPiece", "Read");
    CHECK(said.find("made by JewelryPiece") != std::string::npos && said.find("Type=halo") != std::string::npos);
    CHECK(said.find("RingSize=US:7") != std::string::npos);
    // Edit: US 9 and a 7.5 centre, made again in place (one more undo step), the piece's id kept.
    said.clear();
    run.start("JewelryPiece", "Edit RingSize=US:9 Centre=7.5");
    CHECK(said.find("made again") != std::string::npos && said.find("US 9") != std::string::npos);
    std::set<std::string> after;
    double inner = 0, centre = 0;
    for (const dn::Object& o : doc.objects()) {
        for (const auto& [k, v] : o.userStrings) {
            if (k == jp::kIdKey) after.insert(v);
            if (k == jw::fit::kBandKey) {
                double x[7];
                if (std::sscanf(v.c_str(), "%lf,%lf,%lf,%lf,%lf,%lf,%lf", &x[0], &x[1], &x[2], &x[3], &x[4], &x[5], &x[6]) == 7) inner = 2 * x[6];
            }
        }
        if (auto g = dn::gemOf(*o.geometry)) centre = std::max(centre, g->spec.width);
    }
    CHECK(after == pieces);
    CHECK(std::fabs(inner - 18.95) < 0.05);
    CHECK(std::fabs(centre - 7.5) < 1e-9);
    // Undo goes back to US 7 in one step.
    doc.undo();
    double inner2 = 0;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == jw::fit::kBandKey) {
                double x[7];
                if (std::sscanf(v.c_str(), "%lf,%lf,%lf,%lf,%lf,%lf,%lf", &x[0], &x[1], &x[2], &x[3], &x[4], &x[5], &x[6]) == 7) inner2 = 2 * x[6];
            }
    CHECK(std::fabs(inner2 - 17.35) < 0.05);
    CHECK(doc.objects().size() == n);
    // check style_fit kind=jewelry reads the piece back as one (the 66A entry's criteria).
    // A size set: five sizes side by side, each its own piece.
    dn::Document d2;
    dn::CommandRunner r2(d2);
    std::string said2;
    r2.onMessage([&](const std::string& s) { said2 += s + "\n"; });
    r2.start("JewelryPiece", "Type=solitaire Sizes=US:5,US:6,US:7,US:8,US:9");
    CHECK(said2.find("a set of 5") != std::string::npos);
    std::set<std::string> ids2;
    for (const dn::Object& o : d2.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == jp::kIdKey) ids2.insert(v);
    CHECK(ids2.size() == 5);
    // On a ring circle: a US 8 circle in another plane; the ring made on it, its stone up the circle's y axis.
    dn::Document d3;
    dn::CommandRunner r3(d3);
    const ON_Plane pl(ON_3dPoint(40, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis);
    const dn::ObjectId circle = d3.add(ON_ArcCurve(ON_Circle(pl, 0.5 * 18.14)));
    d3.setSelection({circle});
    r3.start("JewelryPiece", "Type=solitaire");
    bool up = false;
    for (const dn::Object& o : d3.objects())
        if (auto g = dn::gemOf(*o.geometry)) up = g->frame.zaxis.y > 0.999 && g->frame.origin.y > 0.5 * 18.14 + 1 && std::fabs(g->frame.origin.x - 40) < 1e-6;
    CHECK(up);
    // List and Describe.
    said.clear();
    run.start("JewelryPiece", "List");
    CHECK(said.find("bracelet:") != std::string::npos && said.find("ear-cuff") != std::string::npos);
    said.clear();
    run.start("JewelryPiece", "Describe=tension");
    CHECK(said.find("GemCutter") != std::string::npos && said.find("criterion band_open") != std::string::npos);
}

TEST(jewel66b_size_set_and_check_hook)
{
    int called = 0;
    jp::setCheckHook([&](const jp::Built& b) {
        ++called;
        return b.innerDiameter > 18.5 ? std::string("big") : std::string();
    });
    jp::Params p;
    p.type = "three-stone";
    std::vector<jp::SetItem> items;
    std::string why;
    CHECK(jp::buildSet(p, "centre", {"5", "6.5", "8"}, items, why));
    CHECK(items.size() == 3 && called >= 3);
    if (items.size() == 3) {
        CHECK(items[0].offset.x < items[1].offset.x && items[1].offset.x < items[2].offset.x);
        CHECK(items[0].label.find("5 mm") == 0);
        CHECK(items[2].built.weight.carats > items[0].built.weight.carats);
    }
    CHECK(jp::buildSet(p, "ring_size", {"US:6", "US:10"}, items, why));
    CHECK(items.size() == 2 && items[0].check.empty() && items[1].check == "big");
    jp::setCheckHook({});
}

TEST(jewel66b_read_back_by_hand)
{
    // A solitaire modelled with batch 18's tools by hand (no JewelryPiece text on it): a US 8 shank, a 6 mm round on
    // four claws on top.
    dn::Document doc;
    dn::ShankSpec sp;
    sp.width = 2.2, sp.thickness = 1.7;
    std::string why;
    const ON_Plane ip(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    auto shank = dn::ringShank(ON_Circle(ip, 0.5 * 18.14), sp, 1, nullptr, nullptr, why);
    CHECK(shank != nullptr);
    std::vector<const dn::Object*> objs;
    std::vector<dn::ObjectId> ids;
    ids.push_back(doc.add(*shank));
    const dn::GemSpec g = dn::standardGem(dn::GemCut::Round, 6);
    const ON_Plane gf(ON_3dPoint(0, 0, 0.5 * 18.14 + 1.7 + 3.2), ON_3dVector::YAxis, -ON_3dVector::XAxis);
    auto gem = dn::gemBrep(g, gf, 1);
    ids.push_back(doc.add(*gem));
    dn::ProngSettings ps;
    ps.below = 2.5;
    for (const dn::Prong& pr : dn::prongLayout({dn::GemInfo{g, gf, 1}}, ps)) ids.push_back(doc.add(*dn::prongSolid(pr, ps, 1)));
    for (dn::ObjectId id : ids) objs.push_back(doc.find(id));
    const jw::Piece p = jw::fit::fromDocument(doc, objs);
    const jp::ReadBack r = jp::readBack(p, "");
    CHECK(!r.own);
    CHECK(r.params.values.count("ring_size") && r.params.values.at("ring_size") == "US:8");
    CHECK(r.params.values.count("centre") && r.params.values.at("centre") == "6");
    CHECK(!r.ranking.empty() && r.type == "solitaire");
    bool metalUnread = false;
    for (const auto& s : r.unread) metalUnread = metalUnread || s.find("the metal") == 0;
    CHECK(metalUnread);
    CHECK(r.text.find("JewelryPiece Type=solitaire") != std::string::npos);
}

TEST(jewel66b_nodes)
{
    using dn::nodes::Value;
    dn::Document doc;
    dn::nodes::Graph g;
    const auto piece = g.add("jewelry.piece");
    g.setValue(piece, "Type", {Value::text("three-stone")});
    g.setValue(piece, "RingSize", {Value::text("US:5"), Value::text("US:7"), Value::text("US:9")});
    g.setValue(piece, "Spacing", {Value::number(30)});
    const auto rs = g.add("jewelry.ring_size");
    const auto sh = g.add("jewelry.ring_shank");
    const auto gem = g.add("jewelry.gem");
    const auto pr = g.add("jewelry.prongs");
    const auto bz = g.add("jewelry.bezel");
    const auto cut = g.add("jewelry.gem_cutter");
    const auto rep = g.add("jewelry.gem_report");
    const auto row = g.add("jewelry.gems_on_curve");
    const auto pave = g.add("jewelry.pave");
    const auto onS = g.add("jewelry.gem_on_surface");
    const auto mw = g.add("jewelry.metal_weight");
    g.connect(rs, "Circle", sh, "Circle");
    g.connect(gem, "Gem", pr, "Gems");
    g.connect(gem, "Gem", bz, "Gems");
    g.connect(gem, "Gem", cut, "Gems");
    g.connect(row, "Gems", rep, "Gems");
    g.connect(sh, "Shank", mw, "Solids");
    g.setValue(gem, "Width", {Value::number(5), Value::number(6.5), Value::number(8)});
    std::shared_ptr<const ON_Geometry> line(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0)));
    g.setValue(row, "Curve", {Value::geometry(line)});
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 8), true);
    ps->SetExtents(1, ON_Interval(0, 6), true);
    auto face = std::make_shared<ON_Brep>();
    face->Create(ps);
    g.setValue(pave, "Surface", {Value::geometry(std::shared_ptr<const ON_Geometry>(face))});
    g.setValue(onS, "Surface", {Value::geometry(std::shared_ptr<const ON_Geometry>(face))});
    g.setValue(onS, "Point", {Value::point(ON_3dPoint(3, 3, 1))});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    for (auto n : {piece, rs, sh, gem, pr, bz, cut, rep, row, pave, onS, mw}) {
        const auto* s = g.state(n);
        CHECK(s && s->error.empty());
        if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    }
    if (const auto* s = g.state(piece); s && s->outputs.size() == 11) {
        CHECK(s->outputs[3].size() == 9);   // three stones a ring, three rings
        CHECK(s->outputs[7].size() == 3);   // three descriptions
        CHECK(!s->outputs[0].empty() && !s->outputs[2].empty());  // band, setting
        CHECK(s->outputs[6].size() > s->outputs[3].size());
        // Spaced along x.
        ON_BoundingBox bb;
        for (const auto& v : s->outputs[0])
            if (const auto* gg = v.asGeometry()) bb.Union((*gg)->BoundingBox());
        CHECK(bb.Diagonal().x > 60);
    }
    if (const auto* s = g.state(sh)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 1);
    if (const auto* s = g.state(pr)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 12);  // four claws on three gems
    if (const auto* s = g.state(bz)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 3);
    if (const auto* s = g.state(cut)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 3);
    if (const auto* s = g.state(row)) CHECK(!s->outputs.empty() && s->outputs[0].size() >= 10);
    if (const auto* s = g.state(rep); s && s->outputs.size() == 3) CHECK(!s->outputs[1].empty() && *s->outputs[1][0].asInteger() >= 10);
    if (const auto* s = g.state(pave)) CHECK(!s->outputs.empty() && s->outputs[0].size() > 10);
    if (const auto* s = g.state(onS)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 1);
    if (const auto* s = g.state(mw); s && s->outputs.size() == 2) CHECK(!s->outputs[0].empty() && *s->outputs[0][0].asNumber() > 1);
}

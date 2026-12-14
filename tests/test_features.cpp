// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Features of a solid (batch 32B, docs/commands/ai_native_features.md, section 4 rows 6-8): list_features reads holes
// (through, blind, counterbored), their patterns, bosses, slots, pockets and shells; a filleted boss's side cylinder is
// not a fillet (and list_faces says the same); send_input feature= gives MoveHole the hole as a click on its edge would.
// DNURBS's own kernel here; filleted edges (OCCT) are in tests/occt/test_occt_features.cpp.
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

constexpr double kTol = 0.001;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0),
                       P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(base, ON_3dVector::ZAxis), r)), ON_3dVector(0, 0, h), true, kTol, why);
}

std::unique_ptr<ON_Brep> op(const ON_Brep& a, const ON_Brep& b, dn::BooleanOp o)
{
    dn::BooleanResult r = dn::booleanSolids(a, b, o, kTol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

double val(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Number ? i->number : -1e9;
}
bool flag(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Bool && i->flag;
}
std::string text(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Text ? i->text : std::string();
}
bool near(double a, double b, double t = 1e-3) { return std::abs(a - b) <= t; }

std::vector<const dn::Info*> ofType(const dn::Info& list, const std::string& type)
{
    std::vector<const dn::Info*> out;
    if (const dn::Info* rows = list.get("features"))
        for (const dn::Info& r : rows->list)
            if (text(r, "type") == type) out.push_back(&r);
    return out;
}

// The plate of row 6: 60 x 40 x 8, two through holes D6 at (10, 10) and (50, 10), and a counterbored hole D6 at
// (30, 28): its counterbore D11, 4 deep.
std::unique_ptr<ON_Brep> plateWithHoles()
{
    auto plate = box(0, 0, 0, 60, 40, 8);
    for (const ON_3dPoint& c : {P(10, 10, -1), P(50, 10, -1), P(30, 28, -1)}) {
        auto cut = cylinder(c, 3, 10);
        plate = plate && cut ? op(*plate, *cut, dn::BooleanOp::Difference) : nullptr;
    }
    auto cb = cylinder(P(30, 28, 4), 5.5, 5);
    return plate && cb ? op(*plate, *cb, dn::BooleanOp::Difference) : nullptr;
}

}  // namespace

// Row 6 (without the fillets: OCCT's test has those): three holes with their sizes; the counterbore's.
TEST(features_6_plate_holes)
{
    auto plate = plateWithHoles();
    CHECK(plate != nullptr);
    if (!plate) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*plate);
    const dn::Info list = dn::listFeatures(doc, *doc.find(id));
    const auto holes = ofType(list, "hole");
    CHECK(holes.size() == 3);
    int plain = 0, counterbored = 0;
    for (const dn::Info* h : holes) {
        CHECK(near(val(*h, "diameter"), 6));
        CHECK(flag(*h, "through"));
        CHECK(near(val(*h, "depth"), 8));
        CHECK(h->get("faces") && !h->get("faces")->list.empty());
        CHECK(h->get("edges") && !h->get("edges")->list.empty());
        if (const dn::Info* cb = h->get("counterbore")) {
            ++counterbored;
            CHECK(near(val(*cb, "diameter"), 11) && near(val(*cb, "depth"), 4));
            // It starts on the top, where the counterbore is.
            const dn::Info* s = h->get("start");
            CHECK(s && s->list.size() == 3 && near(s->list[2].number, 8) && near(s->list[0].number, 30));
        } else {
            ++plain;
        }
    }
    CHECK(plain == 2 && counterbored == 1);
    CHECK(ofType(list, "fillet").empty() && ofType(list, "shell").empty());
    // Faces are list_faces' indices: each hole's faces say which feature lists them.
    const dn::Info faces = dn::listFaces(doc, *doc.find(id));
    int marked = 0;
    for (const dn::Info& r : faces.get("faces")->list)
        if (r.get("feature")) ++marked;
    CHECK(marked >= 3);
}

// Blind holes in a circle: one pattern of 6, each hole naming it.
TEST(features_blind_holes_circular_pattern)
{
    auto plate = box(-30, -30, 0, 30, 30, 10);
    for (int k = 0; k < 6 && plate; ++k) {
        const double a = k * ON_PI / 3;
        auto cut = cylinder(P(20 * std::cos(a), 20 * std::sin(a), 6), 2, 5);
        plate = cut ? op(*plate, *cut, dn::BooleanOp::Difference) : nullptr;
    }
    CHECK(plate != nullptr);
    if (!plate) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*plate);
    const dn::Info list = dn::listFeatures(doc, *doc.find(id));
    const auto holes = ofType(list, "hole");
    CHECK(holes.size() == 6);
    for (const dn::Info* h : holes) CHECK(!flag(*h, "through") && near(val(*h, "depth"), 4) && near(val(*h, "diameter"), 4));
    const auto patterns = ofType(list, "pattern");
    CHECK(patterns.size() == 1);
    if (patterns.size() != 1) return;
    const dn::Info& p = *patterns[0];
    CHECK(text(p, "arrangement") == "circular" && near(val(p, "count"), 6) && near(val(p, "radius"), 20) && near(val(p, "angle_step"), 60, 0.01));
    CHECK(flag(p, "full_circle"));
    for (const dn::Info* h : holes) CHECK(near(val(*h, "pattern"), val(p, "index")));
}

// A round boss and a straight pocket on a plate; a box hollowed with an open top is a shell 2 thick.
TEST(features_boss_pocket_shell)
{
    auto plate = box(0, 0, 0, 80, 50, 6);
    auto boss = cylinder(P(20, 25, 6), 8, 10);
    auto withBoss = plate && boss ? op(*plate, *boss, dn::BooleanOp::Union) : nullptr;
    auto pocket = box(45, 15, 3, 70, 35, 10);
    auto part = withBoss && pocket ? op(*withBoss, *pocket, dn::BooleanOp::Difference) : nullptr;
    CHECK(part != nullptr);
    if (part) {
        dn::Document doc;
        const dn::ObjectId id = doc.add(*part);
        const dn::Info list = dn::listFeatures(doc, *doc.find(id));
        const auto bosses = ofType(list, "boss");
        CHECK(bosses.size() == 1);
        if (!bosses.empty()) CHECK(near(val(*bosses[0], "diameter"), 16) && near(val(*bosses[0], "height"), 10));
        const auto pockets = ofType(list, "pocket");
        CHECK(pockets.size() == 1);
        if (!pockets.empty())
            CHECK(near(val(*pockets[0], "length"), 25) && near(val(*pockets[0], "width"), 20) && near(val(*pockets[0], "depth"), 3));
        CHECK(ofType(list, "hole").empty());
    }
    auto outer = box(0, 0, 0, 50, 30, 20);
    auto inner = box(2, 2, 2, 48, 28, 25);
    auto shelled = outer && inner ? op(*outer, *inner, dn::BooleanOp::Difference) : nullptr;
    CHECK(shelled != nullptr);
    if (shelled) {
        dn::Document doc;
        const dn::ObjectId id = doc.add(*shelled);
        const dn::Info list = dn::listFeatures(doc, *doc.find(id));
        const auto shells = ofType(list, "shell");
        CHECK(shells.size() == 1);
        if (!shells.empty()) CHECK(near(val(*shells[0], "thickness"), 2) && shells[0]->get("faces")->list.size() == 5);
    }
}

// Row 8: a boss turned with a rounded foot (R2, concave) and a rounded top edge (R1.5, convex): the two rounds are
// fillets, the boss's side cylinder between them is not (list_faces says the same).
TEST(features_8_filleted_boss_side_not_fillet)
{
    ON_PolyCurve profile;
    auto line = [&](const ON_3dPoint& a, const ON_3dPoint& b) { profile.Append(new ON_LineCurve(a, b)); };
    auto arc = [&](const ON_3dPoint& a, const ON_3dPoint& m, const ON_3dPoint& b) { profile.Append(new ON_ArcCurve(ON_Arc(a, m, b))); };
    const double s = std::sqrt(0.5);
    line(P(0, 0, 0), P(30, 0, 0));
    line(P(30, 0, 0), P(30, 0, 5));
    line(P(30, 0, 5), P(12, 0, 5));
    arc(P(12, 0, 5), P(12 - 2 * s, 0, 7 - 2 * s), P(10, 0, 7));  // the foot, centre (12, 7)
    line(P(10, 0, 7), P(10, 0, 18.5));
    arc(P(10, 0, 18.5), P(8.5 + 1.5 * s, 0, 18.5 + 1.5 * s), P(8.5, 0, 20));  // the top edge, centre (8.5, 18.5)
    line(P(8.5, 0, 20), P(0, 0, 20));
    line(P(0, 0, 20), P(0, 0, 0));
    std::string why;
    auto turned = dn::revolveCurve(profile, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
    CHECK(turned != nullptr);
    if (!turned) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*turned);
    const dn::Info list = dn::listFeatures(doc, *doc.find(id));
    const auto fillets = ofType(list, "fillet");
    CHECK(fillets.size() == 2);
    int convex = 0, concave = 0;
    for (const dn::Info* f : fillets) {
        if (flag(*f, "convex")) {
            ++convex;
            CHECK(near(val(*f, "radius"), 1.5));
        } else {
            ++concave;
            CHECK(near(val(*f, "radius"), 2));
        }
    }
    CHECK(convex == 1 && concave == 1);
    const dn::Info faces = dn::listFaces(doc, *doc.find(id));
    int cylinders = 0, flagged = 0;
    for (const dn::Info& r : faces.get("faces")->list) {
        CHECK(r.get("fillet") != nullptr);  // always given now (one recognizer, no OCCT needed)
        if (flag(r, "fillet")) ++flagged;
        if (text(r, "type") == "cylinder" && near(val(r, "radius"), 10)) {
            ++cylinders;
            CHECK(!flag(r, "fillet"));
        }
    }
    CHECK(cylinders >= 1 && flagged == 2);
}

// Row 7: MoveHole given the hole with feature= moves it as a click on its edge does; wrong numbers and prompts say why.
TEST(features_7_movehole_by_feature)
{
    auto plate = box(0, 0, 0, 40, 30, 5);
    auto cut = cylinder(P(10, 10, -1), 2, 7);
    auto part = plate && cut ? op(*plate, *cut, dn::BooleanOp::Difference) : nullptr;
    CHECK(part != nullptr);
    if (!part) return;
    auto run = [&](bool byFeature) -> std::unique_ptr<dn::Document> {
        auto doc = std::make_unique<dn::Document>();
        const dn::ObjectId id = doc->add(*part);
        dn::CommandRunner r{*doc};
        r.typed("MoveHole");
        if (byFeature) {
            const dn::FeatureGiven g = dn::featureInput(*doc, r.prompt(), id, 0);
            CHECK(g.input.has_value() && g.why.empty());
            if (!g.input) return nullptr;
            r.input(*g.input);
        } else {
            const dn::Info list = dn::listFeatures(*doc, *doc->find(id));
            const int edge = int(list.get("features")->list[0].get("edges")->list[0].number);
            std::string why;
            const auto in = dn::partInput(*doc, r.prompt(), id, -1, edge, why);
            CHECK(in.has_value());
            if (!in) return nullptr;
            r.input(*in);
        }
        r.typed("");  // Enter: that hole
        r.typed("0,0,0");
        r.typed("15,5,0");
        CHECK(!r.active());
        return doc;
    };
    auto a = run(true), b = run(false);
    CHECK(a && b);
    if (!a || !b) return;
    auto holeAt = [](dn::Document& d) {
        const dn::Object& o = d.objects().back();
        const dn::Info list = dn::listFeatures(d, o);
        const auto holes = ofType(list, "hole");
        return holes.size() == 1 && holes[0]->get("start") ? *holes[0]->get("start") : dn::Info();
    };
    const dn::Info ha = holeAt(*a), hb = holeAt(*b);
    CHECK(ha.list.size() == 3 && hb.list.size() == 3);
    if (ha.list.size() == 3 && hb.list.size() == 3) {
        CHECK(near(ha.list[0].number, 25) && near(ha.list[1].number, 15));
        for (int k = 0; k < 3; ++k) CHECK(near(ha.list[size_t(k)].number, hb.list[size_t(k)].number));
    }
    // Refusals change nothing and say why.
    dn::Document doc;
    const dn::ObjectId id = doc.add(*part);
    dn::CommandRunner r{doc};
    r.typed("MoveHole");
    CHECK(dn::featureInput(doc, r.prompt(), id, 7).why.find("no feature 7") != std::string::npos);
    CHECK(dn::featureInput(doc, r.prompt(), 999, 0).why.find("No object with id 999") != std::string::npos);
    dn::Prompt point;
    point.text = "Point to move from";
    CHECK(dn::featureInput(doc, point, id, 0).why.find("not asking for faces or edges") != std::string::npos);
    // A command asking for faces gets the hole's faces.
    dn::Prompt faces;
    faces.pickFaces = true;
    const dn::FeatureGiven g = dn::featureInput(doc, faces, id, 0);
    CHECK(g.input && (g.input->kind == dn::Input::Kind::Face || g.input->kind == dn::Input::Kind::Faces));
}

// Batch 33B (docs/commands/ai_native_intents.md, row 9): four holes in a straight row are a linear pattern with their
// spacing (three in a line were taken for a circle of radius 1e14).
TEST(features_row_of_four_holes_linear)
{
    auto plate = box(0, 100, 0, 120, 140, 8);
    for (double x : {20.0, 40.0, 60.0, 80.0}) {
        auto cut = cylinder(P(x, 120, -1), 2.5, 10);
        plate = plate && cut ? op(*plate, *cut, dn::BooleanOp::Difference) : nullptr;
    }
    CHECK(plate != nullptr);
    if (!plate) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*plate);
    const dn::Info list = dn::listFeatures(doc, *doc.find(id));
    CHECK(ofType(list, "hole").size() == 4);
    const auto rows = ofType(list, "pattern");
    CHECK(rows.size() == 1 && text(*rows[0], "arrangement") == "linear" && near(val(*rows[0], "spacing"), 20) && near(val(*rows[0], "count"), 4));
}

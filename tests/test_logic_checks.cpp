// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): the modeling pitfalls checked automatically. Solids made inward are
// turned outward with a note and check valid reports one that is still inward; intents refuse what clearly cannot work
// with a value that does; a revolved profile with corners inside one curve gives a face per smooth piece; a SubD cage's
// genus and openings, bridges of unequal openings refused, extraordinary points in sharp places; a polysurface's faces
// and edges found again by what they are. Card 35L-C: the methods topics of the modeling guide (their examples and ★
// changes run in test_command_guides.cpp).
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/BrepWhere.h"
#include "core/CageTopology.h"
#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/IntentChecks.h"
#include "core/Intents.h"
#include "core/ModelCheck.h"
#include "core/ModelingGuide.h"
#include "core/ObjectInfo.h"
#include "core/SolidOrientation.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

int faceTowards(const ON_Brep& b, const ON_3dVector& n)
{
    int best = -1;
    double bestDot = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-9)) continue;
        if (b.m_F[i].m_bRev) pl.Flip();
        if (pl.zaxis * n > bestDot) bestDot = pl.zaxis * n, best = i;
    }
    return best;
}

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    std::string all() const
    {
        std::string s;
        for (const auto& m : said) s += m + " | ";
        return s;
    }
    const dn::Object& last() const { return doc.objects().back(); }
};

const dn::Info* topologyOf(const dn::Info& row) { return row.get("topology"); }
int intOf(const dn::Info* i, const char* k)
{
    const dn::Info* v = i ? i->get(k) : nullptr;
    return v ? int(std::lround(v->number)) : -999;
}

}  // namespace

// Row 2: a solid that came out inside out is turned outward, and said so; check valid reports one left inward.
TEST(logic_checks_1_solid_orientation)
{
    auto b = box(10, 10, 5);
    CHECK(dn::signedSolidVolume(*b) > 0);
    b->Flip();
    CHECK(dn::signedSolidVolume(*b) < 0);
    // check valid: reported, not changed.
    const dn::CheckResult c = dn::checkGeometry(*b, 0.001);
    CHECK(c.valid && c.inward && c.volume < 0 && has(c.summary, "INWARD"));
    {
        dn::Document doc;
        const dn::ObjectId id = doc.add(*b);
        dn::CheckRequest req;
        req.ids = {id};
        req.checks = {"valid"};
        const dn::Info r = dn::runChecks(doc, req);
        CHECK(r.get("pass") && !r.get("pass")->flag);
        CHECK(has(r.json(), "\"inward\":true"));
        CHECK(dn::signedSolidVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())) < 0);  // still inward: check only reports
    }
    const dn::SolidOrientation o = dn::orientSolidOutward(*b);
    CHECK(o.solid && o.flipped && std::abs(o.volume - 500) < 1);
    CHECK(dn::signedSolidVolume(*b) > 0);
    CHECK(!dn::checkGeometry(*b, 0.001).inward);
    const std::string note = dn::orientationNote({o});
    CHECK(has(note, "inside out") && has(note, "turned outward") && has(note, "+500"));
    CHECK(dn::orientationNote({dn::orientSolidOutward(*b)}) == " Volume +500 (normals out).");
    // The commands say the volume's sign: a closed profile revolved, a curve extruded solid, an extrusion capped, ToNURBS.
    {
        Run r;
        r.line("Polyline 10,0,0 20,0,0 20,0,10 10,0,10 Close");
        r.doc.setSelection({r.last().id});
        r.line("Revolve 0,0,0 0,0,10 360");
        CHECK(has(r.all(), "(normals out)"));
        CHECK(dn::signedSolidVolume(*ON_Brep::Cast(r.last().geometry.get())) > 0);
    }
    {
        Run r;
        r.line("Circle 0,0,0 5");
        r.doc.setSelection({r.last().id});
        r.line("ExtrudeCrv Solid=Yes 10");
        CHECK(has(r.all(), "1 solid made. Volume +"));
    }
    {
        Run r;
        r.line("Circle 0,0,0 5");
        r.doc.setSelection({r.last().id});
        r.line("ExtrudeCrv 10");
        r.doc.setSelection({r.last().id});
        r.line("Cap");
        CHECK(has(r.all(), "1 solid made. Volume +"));
        CHECK(dn::signedSolidVolume(*ON_Brep::Cast(r.last().geometry.get())) > 0);
    }
    {
        Run r;
        r.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
        r.doc.setSelection({r.last().id});
        r.line("ToNURBS");
        CHECK(has(r.all(), "(normals out)"));
    }
}

// A closed profile drawn as one curve with corners in it: each smooth piece its own face, and said.
TEST(logic_checks_2_revolve_kinks)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(10, 0, 0), P(20, 0, 0), P(20, 0, 10), P(10, 0, 10), P(10, 0, 0)}) pl.Append(p);
    ON_PolylineCurve poly(pl);
    ON_NurbsCurve nc;
    CHECK(poly.GetNurbForm(nc));  // one NURBS curve, degree 1: corners inside one curve
    std::string why;
    dn::RevolveOptions split;
    split.splitAtKinks = true;  // as the Revolve command asks
    auto b = dn::revolveCurve(nc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why, &split);
    CHECK(b != nullptr);
    if (b) {
        CHECK(b->m_F.Count() == 4);
        CHECK(b->IsSolid());
        CHECK(dn::signedSolidVolume(*b) > 0);
    }
    CHECK(has(why, "turns a corner at 3 points"));
    // A smooth curve is one face, with nothing said.
    ON_Circle circ(ON_Plane(P(15, 0, 5), ON_3dVector::XAxis, ON_3dVector::ZAxis), 3);
    ON_NurbsCurve smooth;
    circ.GetNurbForm(smooth);
    std::string none;
    auto t = dn::revolveCurve(smooth, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, none, &split);
    // Other callers (jewellery, holes, round solids) keep one face per curve.
    std::string quiet;
    auto one = dn::revolveCurve(nc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, quiet);
    CHECK(one && one->m_F.Count() == 1 && quiet.empty());
    CHECK(t && t->m_F.Count() == 1 && none.empty());
}

// Row 3: a SubD cage's genus and openings; an opening bridge with unequal counts refused, saying what to take out.
TEST(logic_checks_3_cage_topology)
{
    {
        Run r;
        r.line("SubDTorus AroundFaces=8 VerticalFaces=4 0,0,0 10 2");
        const dn::Info row = dn::objectDetails(r.doc, r.last());
        const dn::Info* t = topologyOf(row);
        CHECK(t != nullptr);
        CHECK(intOf(t, "genus") == 1 && intOf(t, "openings") == 0 && intOf(t, "euler") == 0);
    }
    {
        // A torus with two faces taken out: one hole through, two openings (the card's row 3).
        Run r;
        r.line("SubDTorus AroundFaces=8 VerticalFaces=4 0,0,0 10 2");
        const auto* sd = ON_SubD::Cast(r.last().geometry.get());
        dn::SubDNet net = dn::subdNet(*sd);
        CHECK(net.faces.size() == 32);
        net.faces.erase(net.faces.begin() + 20);
        net.faces.erase(net.faces.begin() + 3);
        auto open = dn::subdOfNet(net);
        CHECK(open != nullptr);
        if (open) {
            const dn::ObjectId id = r.doc.add(*open);
            const dn::Info row = dn::objectDetails(r.doc, *r.doc.find(id));
            const dn::Info* t = topologyOf(row);
            CHECK(intOf(t, "genus") == 1 && intOf(t, "openings") == 2);
            CHECK(t && has(t->json(), "g 1 (one hole through), b 2 (openings)"));
        }
    }
    {
        Run r;
        r.line("SubDCylinder Caps=No 0,0,0 5 10");
        const dn::Info row = dn::objectDetails(r.doc, r.last());
        const dn::Info* t = topologyOf(row);
        CHECK(intOf(t, "genus") == 0 && intOf(t, "openings") == 2);
    }
    {
        Run r;
        r.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10");
        const dn::Info row = dn::objectDetails(r.doc, r.last());
        const dn::Info* t = topologyOf(row);
        CHECK(intOf(t, "genus") == 0 && intOf(t, "openings") == 0 && intOf(t, "euler") == 2);
    }
    // Bridge: 4 points against 6 refused before anything is made.
    {
        Run r;
        r.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 20,20,0 20");
        dn::SubDNet net = dn::subdNet(*ON_SubD::Cast(r.last().geometry.get()));
        std::vector<int> px, mx;
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const ON_3dVector n = net.normal(int(f));
            const ON_3dPoint c = net.center(int(f));
            if (n.x > 0.9 && c.z > 10) px.push_back(int(f));  // two faces up on +x: 6 points round
            if (n.x < -0.9 && c.z > 10 && c.y > 10) mx.push_back(int(f));  // one face on -x: 4 points
        }
        CHECK(px.size() == 2 && mx.size() == 1);
        const size_t facesBefore = net.faces.size();
        std::string why;
        const auto made = dn::bridgeRegions(net, px, mx, 2, &why);
        CHECK(made.empty());
        CHECK(has(why, "6 and 4 points") && has(why, "Take out a region with 4 points") && has(why, "1 x 1 faces"));
        (void)facesBefore;
        // Equal counts bridge.
        dn::SubDNet net2 = dn::subdNet(*ON_SubD::Cast(r.last().geometry.get()));
        std::vector<int> a, b;
        for (size_t f = 0; f < net2.faces.size(); ++f) {
            const ON_3dVector n = net2.normal(int(f));
            const ON_3dPoint c = net2.center(int(f));
            if (n.x > 0.9 && c.z > 10 && c.y > 10) a.push_back(int(f));
            if (n.x < -0.9 && c.z > 10 && c.y > 10) b.push_back(int(f));
        }
        std::string why2;
        CHECK(!dn::bridgeRegions(net2, a, b, 2, &why2).empty());
    }
    CHECK(dn::bridgeCountAdvice(8, 8).empty());
    CHECK(has(dn::bridgeCountAdvice(8, 12), "2 x 4 faces, or 3 x 3 faces") && has(dn::bridgeCountAdvice(8, 12), "1 x 3 faces, or 2 x 2 faces"));
}

// Extraordinary points where the cage bends sharply are named; a smooth sphere-like cage has none flagged.
TEST(logic_checks_4_sharp_extraordinary)
{
    {
        Run r;
        r.line("SubDSphere 0,0,0 10");
        const auto t = dn::partTopo(r.last());
        CHECK(t.has_value());
        if (t) {
            const dn::SubDQuality q = dn::subdQuality(*t);
            CHECK(dn::sharpExtraordinary(*t, q.extraordinary).empty());
        }
    }
    {
        // A cube cage (8 points of 3 edges, 90 degrees between faces) next to a fine flat region: its corners are flagged.
        dn::SubDNet net;
        net.pts = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
        net.faces = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
        auto s = dn::subdOfNet(net);
        CHECK(s != nullptr);
        if (s) {
            const dn::PartTopo t = dn::subdTopo(*s);
            const dn::SubDQuality q = dn::subdQuality(t);
            double typical = 0;
            const auto sharp = dn::sharpExtraordinary(t, q.extraordinary, &typical);
            // Every point bends 90 degrees here: as much as the typical one, so none stands out.
            CHECK(sharp.empty() && std::abs(typical - 90) < 1);
        }
    }
    {
        // A flat 4 x 4 sheet with a sharp peak of four triangles in one cell: the 5-edge points round its foot are flagged.
        dn::SubDNet net;
        for (int j = 0; j <= 4; ++j)
            for (int i = 0; i <= 4; ++i) net.pts.push_back(P(i * 10.0, j * 10.0, 0));
        auto at = [](int i, int j) { return j * 5 + i; };
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
                if (!(i == 2 && j == 2)) net.faces.push_back({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        // The face at (2, 2) split into a triangle fan corner: replace it by two faces meeting at a new point raised high.
        net.pts.push_back(P(25, 25, 30));
        const int m = int(net.pts.size()) - 1;
        net.faces.push_back({at(2, 2), at(3, 2), m});
        net.faces.push_back({at(3, 2), at(3, 3), m});
        net.faces.push_back({at(3, 3), at(2, 3), m});
        net.faces.push_back({at(2, 3), at(2, 2), m});
        auto s = dn::subdOfNet(net);
        CHECK(s != nullptr);
        if (s) {
            const dn::PartTopo t = dn::subdTopo(*s);
            const dn::SubDQuality q = dn::subdQuality(t);
            const auto sharp = dn::sharpExtraordinary(t, q.extraordinary);
            CHECK(!sharp.empty());
            // The four 5-edge points round the peak's foot: where the sheet folds up into it.
            CHECK(sharp.size() == 4);
            for (const auto& x : sharp)
                CHECK(x.valence == 5 && std::abs(x.point.z) < 1e-9 && x.point.x >= 20 && x.point.x <= 30 && x.point.y >= 20 && x.point.y <= 30 && x.bendDegrees > 25);
        }
    }
}

// Constraint pre-checks: refused with the reason and a value that works; what fits goes ahead.
TEST(logic_checks_5_intent_prechecks)
{
    dn::Document doc;
    const dn::ObjectId id = doc.add(*box(40, 20, 6));
    const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    auto expand = [&](const std::string& args) { return dn::expandIntent(doc, J(args), ON_Plane::World_xy, 0, {}, dn::json::Value()); };
    const std::string I = std::to_string(id);
    // Fillet: the top's edges, the sides 6 high: radius 7 does not fit, 5 does.
    {
        const auto e = expand("{\"op\": \"fillet\", \"id\": " + I + ", \"face\": " + std::to_string(top) + ", \"radius\": 7}");
        CHECK(has(e.why, "does not fit") && has(e.why, "only 6 across") && has(e.why, "less than 6"));
        CHECK(e.steps.empty());
        CHECK(expand("{\"op\": \"fillet\", \"id\": " + I + ", \"face\": " + std::to_string(top) + ", \"radius\": 5}").why.empty());
    }
    // Every edge: each side face is rounded from both of its sides, so half its height: 4 refused, 2.5 fine.
    {
        std::string all;
        for (int i = 0; i < b->m_E.Count(); ++i) all += (i ? ", " : "") + std::to_string(i);
        const auto e = expand("{\"op\": \"chamfer\", \"id\": " + I + ", \"edges\": [" + all + "], \"distance\": 4}");
        CHECK(has(e.why, "rounded from both sides") && has(e.why, "less than 3"));
        CHECK(expand("{\"op\": \"chamfer\", \"id\": " + I + ", \"edges\": [" + all + "], \"distance\": 2.5}").why.empty());
    }
    // A hole wider than the top face, and one deeper than the plate.
    {
        const auto wide = expand("{\"op\": \"hole\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"diameter\": 30, \"through\": true}");
        CHECK(has(wide.why, "does not fit on face") && has(wide.why, "diameter less than"));
        const auto deep = expand("{\"op\": \"hole\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"diameter\": 5, \"depth\": 8}");
        CHECK(has(deep.why, "only 6 thick") && has(deep.why, "through=true"));
        CHECK(expand("{\"op\": \"hole\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"diameter\": 5, \"depth\": 4}").why.empty());
    }
    // A pocket through the plate, and a rectangular one bigger than the face.
    {
        const auto deep = expand("{\"op\": \"pocket\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"diameter\": 8, \"depth\": 6}");
        CHECK(has(deep.why, "breaks out the other side"));
        const auto big = expand("{\"op\": \"pocket\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"shape\": \"rect\", \"size\": [30, 25], \"depth\": 2}");
        CHECK(has(big.why, "does not fit on face") && has(big.why, "size less than"));
        CHECK(expand("{\"op\": \"pocket\", \"on\": {\"id\": " + I + ", \"face\": " + std::to_string(top) + "}, \"shape\": \"rect\", \"size\": [30, 10], \"depth\": 2}").why.empty());
    }
    // A shell wall thicker than half the plate (closed), or than the plate (open at the top).
    {
        CHECK(has(expand("{\"op\": \"shell\", \"id\": " + I + ", \"thickness\": 3.5}").why, "less than 3"));
        CHECK(expand("{\"op\": \"shell\", \"id\": " + I + ", \"thickness\": 2}").why.empty());
        CHECK(expand("{\"op\": \"shell\", \"id\": " + I + ", \"thickness\": 4, \"open_faces\": [" + std::to_string(top) + "]}").why.empty());
        CHECK(has(expand("{\"op\": \"shell\", \"id\": " + I + ", \"thickness\": 7, \"open_faces\": [" + std::to_string(top) + "]}").why, "less than 6"));
    }
    CHECK(std::abs(dn::workableBelow(6) - 5.4) < 1e-9 && std::abs(dn::workableBelow(3) - 2.7) < 1e-9);
}

// Row 5's selectors: each row's find_again picks that part again, and still does after an edit renumbers them.
TEST(logic_checks_6_find_again)
{
    Run r;
    r.line("Box 0,0,0 60,40,0 20");
    r.line("Cylinder 20,20,20 8 10");
    std::vector<dn::ObjectId> both;
    for (const auto& x : r.doc.objects()) both.push_back(x.id);
    r.doc.setSelection(both);
    r.line("BooleanUnion");
    const dn::Object& o = r.last();
    const auto* b = ON_Brep::Cast(o.geometry.get());
    CHECK(b && b->IsSolid());
    if (!b) return;
    // The boss's top rim: a circle of radius 8 at z 30.
    int rim = -1;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        ON_Arc a;
        if (b->m_E[i].IsArc(nullptr, &a, 1e-6) && std::abs(a.Center().z - 30) < 1e-6) rim = i;
    }
    CHECK(rim >= 0);
    const dn::FindAgain f = dn::brepFindAgain(*b, false, rim, 0.001);
    CHECK(f.unique && has(f.says, "circular edge") && has(f.says, "radius 8") && has(f.says, "at z 30"));
    CHECK(has(f.where.json(), "\"type\":\"circle\"") && has(f.where.json(), "\"z\":30"));
    std::string why;
    const auto again = dn::brepPartsWhere(*b, false, *dn::json::parse(f.where.json()), 0.001, &why);
    CHECK(again && again->size() == 1 && (*again)[0] == rim);
    // list_edges shows it on every row.
    const dn::Info list = dn::listEdges(r.doc, o);
    CHECK(has(list.json(), "\"find_again\":{\"where\":"));
    // A hole elsewhere renumbers the edges; the condition still finds the rim.
    r.line("Cylinder 50,10,-1 3 30");
    r.doc.setSelection({o.id});
    r.line("BooleanDifference");
    r.doc.setSelection({r.last().id});
    r.run.input(dn::Input::enter());
    const auto* b2 = ON_Brep::Cast(r.doc.find(o.id) ? r.doc.find(o.id)->geometry.get() : nullptr);
    CHECK(b2 != nullptr);
    if (b2) {
        const auto found = dn::brepPartsWhere(*b2, false, *dn::json::parse(f.where.json()), 0.001, &why);
        CHECK(found && found->size() == 1);
        if (found && found->size() == 1) {
            ON_Arc a;
            CHECK(b2->m_E[(*found)[0]].IsArc(nullptr, &a, 1e-6) && std::abs(a.Radius() - 8) < 1e-6 && std::abs(a.Center().z - 30) < 1e-6);
        }
    }
    // Faces: the top of the plate (planar, facing up, at z 20) found by its condition.
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    (void)top;
    const auto tops = dn::brepPartsWhere(*b, true, J("{\"type\": \"plane\", \"z\": 20}"), 0.001, &why);
    CHECK(tops && tops->size() == 1);
    CHECK(!dn::brepPartsWhere(*b, true, J("{\"colour\": 1}"), 0.001, &why) && has(why, "does not know 'colour'"));
}

// Card 35L-C: the methods topics are there, written as methods, and each method's example has a ★ change.
TEST(logic_checks_7_methods_guide)
{
    for (const char* n : {"methods", "decomposing", "forming", "editability", "surfacing", "cages", "hard_surface", "repetition"}) {
        const dn::GuideTopic* t = dn::findGuideTopic(n);
        CHECK(t != nullptr);
        if (!t) continue;
        CHECK(t->steps.size() >= 5);
        if (std::string(n) == "methods") continue;
        CHECK(t->examples.size() >= 1);
        for (const auto& e : t->examples) {
            CHECK(e.change.has_value() && !e.change->calls.empty() && !e.change->star.empty());
        }
        const std::string text = dn::guideTopicText(*t);
        CHECK(has(text, "★ Change it later: "));
    }
    // Existing short names still find their topics (no new topic shares a part of their names).
    CHECK(dn::findGuideTopic("subd") == dn::findGuideTopic("mesh_subd"));
    const std::string cages = dn::guideTopicText(*dn::findGuideTopic("cages"));
    CHECK(has(cages, "select_parts id=#1 kind=vertices where={\"boundary\":true}"));
    const std::string forming = dn::guideTopicText(*dn::findGuideTopic("forming"));
    CHECK(has(forming, "set_history_value id=#4 key=scale0 value=0.6"));
}

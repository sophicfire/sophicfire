// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SK-ROUND (docs/commands/sketch_face_model.md, "NURBS edits of Sketch objects"): a Sketch object stays a working
// Sketch object after ChamferEdge and FilletEdge (the round as flat facets) and with SketchChamferEdge / SketchFilletEdge;
// other NURBS edits that leave it unreadable drop the mark; drawing on a plain polysurface says it makes a new object.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchModel.h"
#include "core/SketchNurbsEdit.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
const double kV0 = 3000.0 * 5000.0 * 2042.0;
// The area a quarter round of radius r takes off a corner, as n flat facets: r^2 less the polygon in the quarter circle.
double cornerOff(double r, int n) { return r * r - 0.5 * r * r * n * std::sin(ON_PI / 2 / n); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::setHistoryMessages([this](const std::string& m) { said += m + "\n"; });  // step-end hooks' lines
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    int edge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        double bd = 1e300;
        for (int i = 0; b && i < b->m_E.Count(); ++i) {
            const double d = b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid);
            if (d < bd) bd = d, best = i;
        }
        return bd < 1e-6 ? best : -1;
    }
    // Closed, valid, a Sketch object read back with every edge between two faces: its volume (negative when not).
    double sketchVolume(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        if (!o || !dn::isSketchObject(*o)) return -1;
        auto m = dn::sketchModelOf(doc, id);
        if (!m) return -2;
        for (int e = 0; e < int(m->edges().size()); ++e)
            if (m->edges()[size_t(e)].alive && m->facesOfEdge(e).size() != 2) return -3;
        const ON_Brep* b = brep(id);
        if (!b || !b->IsValid() || !b->IsSolid()) return -4;
        return std::abs(dn::meshVolume(*b));
    }
    dn::ObjectId box(double x, double y, double h)
    {
        char a[64], c[64];
        std::snprintf(a, sizeof a, "%g,%g,0", x, y);
        std::snprintf(c, sizeof c, "%g,%g,%g", x / 2, y / 2, h);
        type({"SketchRectangle", "0,0,0", a, c});
        return doc.objects().back().id;
    }
    // A rectangle drawn by typed corners, pulled to the point `to` (its distance along the face's normal).
    void rectangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& to)
    {
        char s1[80], s2[80], s3[80];
        std::snprintf(s1, sizeof s1, "%.9g,%.9g,%.9g", a.x, a.y, a.z);
        std::snprintf(s2, sizeof s2, "%.9g,%.9g,%.9g", b.x, b.y, b.z);
        std::snprintf(s3, sizeof s3, "%.9g,%.9g,%.9g", to.x, to.y, to.z);
        type({"SketchRectangle", s1, s2, s3});
    }
    void edgeCommand(const char* cmd, const char* sizeName, dn::ObjectId id, const ON_3dPoint& mid, const char* d)
    {
        const int e = edge(id, mid);
        type({cmd, sizeName, d});
        run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
        type({""});
        if (run.active() && run.prompt().text.rfind("Press Enter", 0) == 0) type({""});
    }
};
}  // namespace

TEST(sketch_round_chamfer_then_push_through)
{
    // The user's sequence: a Sketch box, ChamferEdge on a top edge, then a rectangle on the top face pushed through the
    // box (to 842 below the ground): one closed Sketch object with a hole, not a new object.
    Session s;
    const auto id = s.box(3000, 5000, 2042);
    CHECK(s.doc.objects().size() == 1);
    s.edgeCommand("ChamferEdge", "Distance", id, P(1500, 0, 2042), "300");
    const double v1 = kV0 - 0.5 * 300 * 300 * 3000;
    CHECK(near(s.sketchVolume(id), v1, 1e-6));
    auto m = dn::sketchModelOf(s.doc, id);
    CHECK(m && m->faceCount() == 7);
    s.rectangle(P(1000, 1000, 2042), P(2000, 2000, 2042), P(1500, 1500, -842));
    CHECK(s.doc.objects().size() == 1);
    CHECK(near(s.sketchVolume(id), v1 - 1000.0 * 1000 * 2042, 1e-6));
    m = dn::sketchModelOf(s.doc, id);
    CHECK(m && m->faceAt(P(1500, 1500, 2042)) < 0 && m->faceAt(P(1500, 1500, 0)) < 0);  // a hole top to bottom
}

TEST(sketch_round_chamfer_face_drawn_on)
{
    // A rectangle on the chamfer face (slanted), pushed in 100: cut into the box.
    Session s;
    const auto id = s.box(3000, 5000, 2042);
    s.edgeCommand("ChamferEdge", "Distance", id, P(1500, 0, 2042), "300");
    const double v1 = kV0 - 0.5 * 300 * 300 * 3000;
    auto m = dn::sketchModelOf(s.doc, id);
    CHECK(m.has_value());
    if (!m) return;
    const int f = m->faceAt(P(1500, 150, 1892));
    CHECK(f >= 0);
    int brepFace = 0;
    for (int i = 0; i < f; ++i)
        if (m->faces()[size_t(i)].alive) ++brepFace;
    s.type({"SketchRectangle"});
    s.run.input(dn::Input::pickedFace(id, brepFace, P(1000, 100, 1842)));
    s.type({"1000,141.42135624"});  // typed: across the face 1000, up (or down) the slope 100 * sqrt 2
    s.type({"-100"});
    CHECK(s.doc.objects().size() == 1);
    const double side = std::sqrt(2.0) * 100;
    CHECK(near(s.sketchVolume(id), v1 - 1000 * side * 100, 1e-6));
}

TEST(sketch_round_fillet_facets)
{
    // FilletEdge on a vertical edge: the round as 12 flat facets (soft edges between them), still a Sketch object; a
    // rectangle on the top pushed through still cuts.
    Session s;
    dn::setSketchRoundSegments(12);
    const auto id = s.box(3000, 5000, 2042);
    s.edgeCommand("FilletEdge", "Radius", id, P(3000, 5000, 1021), "400");
    const double v1 = kV0 - cornerOff(400, 12) * 2042;
    CHECK(near(s.sketchVolume(id), v1, 1e-6));
    auto m = dn::sketchModelOf(s.doc, id);
    CHECK(m && m->faceCount() == 6 + 12);
    int soft = 0;
    for (const auto& e : m->edges())
        if (e.alive && e.soft) ++soft;
    CHECK(soft == 11);
    CHECK(s.said.find("flat facets") != std::string::npos && s.said.find("SketchToPolysurface") != std::string::npos);
    s.rectangle(P(1000, 1000, 2042), P(2000, 2000, 2042), P(1500, 1500, -842));
    CHECK(s.doc.objects().size() == 1);
    CHECK(near(s.sketchVolume(id), v1 - 1000.0 * 1000 * 2042, 1e-6));
}

TEST(sketch_round_user_file_sequence)
{
    // As the user's file: ChamferEdge on a top edge, FilletEdge on a vertical edge, then rectangles on its
    // faces pushed: every one cuts the box (one object), the box closed and valid all along.
    Session s;
    const auto id = s.box(3000, 5000, 2042);
    s.edgeCommand("ChamferEdge", "Distance", id, P(1500, 0, 2042), "300");
    s.edgeCommand("FilletEdge", "Radius", id, P(3000, 5000, 1021), "400");
    double v = s.sketchVolume(id);
    CHECK(v > 0);
    if (v <= 0) std::printf("user sequence: %g\n%s\n", v, s.said.c_str());
    s.rectangle(P(500, 2000, 2042), P(1500, 3000, 2042), P(1000, 2500, -842));
    CHECK(s.doc.objects().size() == 1);
    CHECK(near(s.sketchVolume(id), v - 1000.0 * 1000 * 2042, 1e-6));
    v = s.sketchVolume(id);
    // On the side (x 0), pushed in 500.
    {
        auto m = dn::sketchModelOf(s.doc, id);
        const int f = m ? m->faceAt(P(0, 4000, 1000)) : -1;
        int brepFace = 0;
        for (int i = 0; i < f; ++i)
            if (m->faces()[size_t(i)].alive) ++brepFace;
        s.type({"SketchRectangle"});
        s.run.input(dn::Input::pickedFace(id, brepFace, P(0, 3500, 500)));
        s.type({"1000,1000", "-500"});
    }
    CHECK(s.doc.objects().size() == 1);
    CHECK(near(s.sketchVolume(id), v - 1000.0 * 1000 * 500, 1e-6));
}

TEST(sketch_round_other_edits_drop_the_mark)
{
    // A NURBS edit that leaves curved faces (a cylinder put in a Sketch object's place): the mark goes, never half a
    // Sketch object.
    Session s;
    const auto id = s.box(100, 100, 100);
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 50), 100);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, true, true));
    CHECK(b != nullptr);
    if (!b) return;
    ON_wString mark;
    s.doc.find(id)->geometry->GetUserString(dn::kSketchKey, mark);
    b->SetUserString(dn::kSketchKey, mark);
    s.doc.beginUndo("Test");
    s.doc.replace(id, *b);
    s.doc.endUndo();
    const dn::Object* o = s.doc.find(id);
    CHECK(o && !dn::isSketchObject(*o) && ON_Brep::Cast(o->geometry.get()));
    // Moved: still a Sketch object.
    const auto id2 = s.box(100, 100, 100);
    s.doc.select(id2);
    s.type({"Move", "0,0,0", "200,0,0"});
    CHECK(near(s.sketchVolume(id2), 1e6, 1e-6));
}

TEST(sketch_round_drawn_on_polysurface_says_so)
{
    // Drawing on a plain polysurface: a new Sketch object, and the command line says why.
    Session s;
    s.type({"Box", "0,0,0", "100,100,0", "50"});
    CHECK(s.doc.objects().size() == 1);
    s.said.clear();
    s.rectangle(P(20, 20, 50), P(60, 60, 50), P(40, 40, 80));
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.said.find("the solid under it is a polysurface") != std::string::npos);
}

TEST(sketch_round_sketch_fillet_edge_command)
{
    // SketchFilletEdge: the size starts from the picked edge (a tenth of the narrower face beside it, rounded), too big
    // says the limit, Segments sets the facets; the result a closed Sketch object that later lines cut.
    Session s;
    const auto id = s.box(3000, 5000, 2042);
    const int e = s.edge(id, P(3000, 5000, 1021));
    s.type({"SketchFilletEdge"});
    s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
    bool segOpt = false, radNum = false;
    for (const auto& o : s.run.prompt().options) {
        if (o.name == "Segments" && o.kind == dn::OptionState::Kind::Number) segOpt = true;
        if (o.name == "Radius" && o.kind == dn::OptionState::Kind::Number && std::atof(o.value.c_str()) == 200) radNum = true;
    }
    CHECK(segOpt && radNum);
    s.said.clear();
    s.type({"5000"});
    CHECK(s.run.active() && s.said.find("too big") != std::string::npos);
    s.type({"Segments=6", "400", ""});
    if (s.run.active()) s.type({""});
    CHECK(!s.run.active());
    CHECK(near(s.sketchVolume(id), kV0 - cornerOff(400, 6) * 2042, 1e-6));
    auto m = dn::sketchModelOf(s.doc, id);
    CHECK(m && m->faceCount() == 6 + 6);
    s.rectangle(P(1000, 1000, 2042), P(2000, 2000, 2042), P(1500, 1500, 1542));
    CHECK(s.doc.objects().size() == 1 && near(s.sketchVolume(id), kV0 - cornerOff(400, 6) * 2042 - 1000.0 * 1000 * 500, 1e-6));
    dn::setSketchRoundSegments(12);
    // Not a Sketch object: refused.
    s.type({"Box", "5000,0,0", "5100,100,0", "100"});
    const auto plain = s.doc.objects().back().id;
    s.said.clear();
    s.type({"SketchFilletEdge"});
    s.run.input(dn::Input::pickedEdge(plain, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.said.find("Pick edges of a Sketch object") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(sketch_round_three_edges_at_a_corner)
{
    // Three edges meeting at a corner: chamfered (flat) and filleted (the corner patch made triangles): closed Sketch
    // objects, and a rectangle pushed into the top still cuts.
    for (const char* cmd : {"SketchChamferEdge", "SketchFilletEdge"}) {
        Session s;
        const auto id = s.box(1000, 1000, 1000);
        s.type({cmd});
        for (const auto& mid : {P(500, 1000, 1000), P(1000, 500, 1000), P(1000, 1000, 500)})
            s.run.input(dn::Input::pickedEdge(id, s.edge(id, mid), ON_3dPoint::UnsetPoint));
        s.type({"100", ""});
        if (s.run.active()) s.type({""});
        CHECK(!s.run.active());
        const double v = s.sketchVolume(id);
        CHECK(v > 0.98e9 && v < 1e9);
        if (v <= 0) std::printf("%s: %g\n%s\n", cmd, v, s.said.c_str());
        s.rectangle(P(200, 200, 1000), P(400, 400, 1000), P(300, 300, 800));
        CHECK(s.doc.objects().size() == 1 && near(s.sketchVolume(id), v - 200.0 * 200 * 200, 1e-6));
    }
}

TEST(sketch_round_concave_edge)
{
    // The inside edge of an L-shaped Sketch block: a round (or chamfer) fills it; still one closed Sketch object.
    for (const char* cmd : {"SketchChamferEdge", "SketchFilletEdge"}) {
        Session s;
        dn::SketchModel l(s.doc.absoluteTolerance());
        l.addPolyline({P(0, 0), P(1000, 0), P(1000, 300), P(300, 300), P(300, 1000), P(0, 1000)}, true);
        l.pushPull(0, l.faces()[0].normal.z > 0 ? 500 : -500);
        const auto ids = dn::storeSketch(s.doc, 0, l);
        CHECK(ids.size() == 1);
        if (ids.size() != 1) continue;
        const auto id = ids[0];
        const double v0 = s.sketchVolume(id);
        CHECK(near(v0, (1000.0 * 300 + 300.0 * 700) * 500, 1e-6));
        s.type({cmd});
        s.run.input(dn::Input::pickedEdge(id, s.edge(id, P(300, 300, 250)), ON_3dPoint::UnsetPoint));
        s.type({"100", ""});
        if (s.run.active()) s.type({""});
        const double v = s.sketchVolume(id);
        CHECK(v > v0 && v < v0 + 100.0 * 100 * 500);
        if (v <= v0) std::printf("%s concave: %g\n%s\n", cmd, v, s.said.c_str());
        s.rectangle(P(50, 50, 500), P(150, 150, 500), P(100, 100, 300));
        CHECK(s.doc.objects().size() == 1 && near(s.sketchVolume(id), v - 100.0 * 100 * 200, 1e-6));
    }
}

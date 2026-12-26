// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Membrane run again on a membrane that was edited as a SubD in between, and a membrane scaled one way
// (docs/commands/membrane.md, section 7). The user, 2026-12-26: "membrane 每次点完done，再点membrane，面就会被细分一次。
// membrane done 之后不能缩放。" What they had done (their command history): a SubD plane of 10 x 10 faces, Membrane
// (400 faces), four faces deleted, Membrane again (1584), mirrored and stitched, Membrane again (12672); then a gumball
// scale along one axis, eight times, that changed nothing and said nothing.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/GenRecord.h"
#include "core/Membrane.h"
#include "core/SubD.h"
#include "core/Gumball.h"
#include "core/Tr.h"
#include "testing.h"

namespace {

using namespace dn;

int facesOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (const ON_SubD* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr) return int(s->FaceCount());
    if (const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr) return m->FaceCount();
    return -1;
}
ObjectId shownLast(const Document& doc)
{
    ObjectId id = 0;
    for (const Object& o : doc.objects())
        if (!o.hidden) id = std::max(id, o.id);
    return id;
}
ON_3dVector sizeOf(const Document& doc, ObjectId id) { return doc.find(id)->geometry->BoundingBox().Diagonal(); }
std::string option(const CommandRunner& run, const char* name)
{
    for (const auto& o : run.prompt().options)
        if (o.name == name) return o.value;
    return "-";
}
ObjectId plane(Document& doc, CommandRunner& run, const char* corner = "0,0,0", const char* other = "100,200,0")
{
    for (const char* w : {"SubDPlane", "XFaces", "10", "YFaces", "10", corner, other}) run.typed(w);
    return shownLast(doc);
}
// The settings are remembered from one run to the next (other tests' too): a first membrane is given them.
const std::initializer_list<const char*> kFresh = {"Output=SubD", "Density=8", "ResultDensity=2", "Thickness=0", "KeepObject=No"};
// Membrane on `id` with what is typed, then Enter: the membrane made.
ObjectId membrane(Document& doc, CommandRunner& run, ObjectId id, std::initializer_list<const char*> typed = {})
{
    doc.setSelection({id});
    run.typed("Membrane");
    for (const char* w : typed) run.typed(w);
    run.typed(std::string());
    return shownLast(doc);
}
// Four faces in the middle taken out, as Delete in face mode does: an edit, through the document.
void deleteFour(Document& doc, ObjectId id)
{
    std::unique_ptr<ON_SubD> s(ON_SubD::Cast(doc.find(id)->geometry->Duplicate()));
    ON_SimpleArray<ON_SubDComponentPtr> del;
    ON_SubDFaceIterator fit = s->FaceIterator();
    int k = 0;
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace(), ++k)
        if (k >= 216 && k < 220) del.Append(ON_SubDComponentPtr::Create(f));
    s->DeleteComponents(del.Array(), size_t(del.Count()), false);
    s->UpdateAllTagsAndSectorCoefficients(true);
    doc.replace(id, *s);
}

}  // namespace

TEST(membrane_again_1_an_edited_net_keeps_its_faces)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), kFresh);
    CHECK(facesOf(doc, first) == 400);  // 10 x 10, ResultDensity 2
    CHECK(hasGenRecord(*doc.find(first)->geometry));
    // Opened again as it is: the same membrane, the same faces.
    const ObjectId again = membrane(doc, run, first);
    CHECK(facesOf(doc, again) == 400);

    deleteFour(doc, again);
    const ON_Geometry& edited = *doc.find(again)->geometry;
    CHECK(facesOf(doc, again) == 396);
    CHECK(!hasGenRecord(edited) && !genRecordOf(edited));  // plain geometry: no double click, drawn as a SubD
    const auto net = membraneNetOf(edited);
    CHECK(net && net->net == 2 && net->cloth == 8);

    // Membrane on it: its faces as they are, on the grid it was made on (the four faces were one cell of it: 99 cells
    // left, two faces along a cell's side, the cloth 8), and it says so. The user's second report, 2026-12-26: with the
    // net itself as the grid, the grid was twice as fine after any SubD command.
    std::string said;
    run.onMessage([&](const std::string& line) { said += line + "\n"; });
    doc.setSelection({again});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "ResultDensity") == "2" && option(run, "Density") == "8");
    CHECK(said.find("its grid is found again (99 cells)") != std::string::npos);
    CHECK(said.find("kept as they are (ResultDensity=2, Density=8)") != std::string::npos);
    run.typed(std::string());
    const ObjectId second = shownLast(doc);
    CHECK(second != again && facesOf(doc, second) == 396);
    CHECK(hasGenRecord(*doc.find(second)->geometry));

    // And again after another edit, and once more: never more faces.
    ObjectId id = second;
    for (int round = 0; round < 3; ++round) {
        std::unique_ptr<ON_Geometry> g(doc.find(id)->geometry->Duplicate());
        leaveMembraneNet(*g);  // the Convert answer
        doc.replace(id, *g);
        const auto left = membraneNetOf(*doc.find(id)->geometry);
        CHECK(left && left->net == 2 && left->cloth == 8);
        id = membrane(doc, run, id);
        CHECK(facesOf(doc, id) == 396);
        CHECK(membraneOfRecord(*genRecordOf(*doc.find(id)->geometry)).faces.size() == 99);  // the grid: never finer
    }

    // An edit that builds the SubD anew (Delete in face mode, Stitch) brings nothing along: the net is still known.
    {
        std::unique_ptr<ON_Geometry> bare(doc.find(id)->geometry->Duplicate());
        removeGenRecord(*bare);
        doc.replace(id, *bare);
        const auto left = membraneNetOf(*doc.find(id)->geometry);
        CHECK(left && left->net == 2 && left->cloth == 8 && !hasGenRecord(*doc.find(id)->geometry));
        doc.replace(id, *bare);  // and edited once more
        CHECK(membraneNetOf(*doc.find(id)->geometry).has_value());
        id = membrane(doc, run, id);
        CHECK(facesOf(doc, id) == 396);
    }

    // What was set for the edited net is not what the next coarse mesh starts with.
    const ObjectId fresh = membrane(doc, run, plane(doc, run, "300,0,0", "400,200,0"));
    CHECK(facesOf(doc, fresh) == 400);

    // Set by hand in the run, it is taken: ResultDensity 4 on the edited net divides it.
    std::unique_ptr<ON_Geometry> g(doc.find(id)->geometry->Duplicate());
    leaveMembraneNet(*g);
    doc.replace(id, *g);
    const ObjectId divided = membrane(doc, run, id, {"ResultDensity=4"});
    CHECK(facesOf(doc, divided) == 4 * 396);
}

// One face taken out on its own: the net is no longer the old grid's cells of two by two, so the net is the grid (its
// faces are still kept), and it says that the grid is finer and why.
TEST(membrane_again_4_a_face_taken_out_on_its_own)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), kFresh);
    CHECK(facesOf(doc, first) == 400);
    {
        std::unique_ptr<ON_SubD> s(ON_SubD::Cast(doc.find(first)->geometry->Duplicate()));
        ON_SubDFaceIterator fit = s->FaceIterator();
        const ON_SubDFace* f = fit.FirstFace();
        for (int k = 0; f && k < 216; ++k) f = fit.NextFace();
        ON_SubDComponentPtr del = ON_SubDComponentPtr::Create(f);
        s->DeleteComponents(&del, 1, false);
        s->UpdateAllTagsAndSectorCoefficients(true);
        doc.replace(first, *s);
    }
    CHECK(facesOf(doc, first) == 399);
    CHECK(!hasGenRecord(*doc.find(first)->geometry) && membraneNetOf(*doc.find(first)->geometry).has_value());  // an edit, though no point is gone
    std::string said;
    run.onMessage([&](const std::string& line) { said += line + "\n"; });
    doc.setSelection({first});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "ResultDensity") == "1" && option(run, "Density") == "4");
    CHECK(said.find("kept as they are (ResultDensity=1, Density=4)") != std::string::npos);
    CHECK(said.find("Its grid is finer than it was (399 cells)") != std::string::npos && said.find("cells of 2 by 2") != std::string::npos);
    run.typed(std::string());
    const ObjectId second = shownLast(doc);
    CHECK(facesOf(doc, second) == 399);
    // What the next coarse mesh starts with is as it was.
    const ObjectId fresh = membrane(doc, run, plane(doc, run, "300,0,0", "400,200,0"));
    CHECK(facesOf(doc, fresh) == 400);
}

TEST(membrane_again_2_a_mesh_result)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), {"Output=Mesh", "Density=8"});
    const int cloth = facesOf(doc, first);
    CHECK(ON_Mesh::Cast(doc.find(first)->geometry.get()) && cloth == 100 * 64);  // the cloth itself: Density 8
    std::unique_ptr<ON_Geometry> g(doc.find(first)->geometry->Duplicate());
    leaveMembraneNet(*g);
    doc.replace(first, *g);
    const auto net = membraneNetOf(*doc.find(first)->geometry);
    CHECK(net && net->net == 8 && net->cloth == 8);
    doc.setSelection({first});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "Density") == "8");  // the grid of 100 cells again, each divided 8 ways
    run.typed(std::string());
    CHECK(facesOf(doc, shownLast(doc)) == cloth);
    CHECK(membraneOfRecord(*genRecordOf(*doc.find(shownLast(doc))->geometry)).faces.size() == 100);
    // Output is remembered: back to SubD for the tests after this one.
    const ObjectId back = membrane(doc, run, plane(doc, run, "300,0,0", "400,200,0"), {"Output=SubD"});
    CHECK(ON_SubD::Cast(doc.find(back)->geometry.get()) != nullptr);
}

TEST(membrane_again_3_scaled_one_way)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), kFresh);
    deleteFour(doc, first);
    const ObjectId holed = membrane(doc, run, first);
    CHECK(facesOf(doc, holed) == 396);
    const ON_3dVector was = sizeOf(doc, holed);

    // Scale1D: twice as long along x, and still a membrane that opens again.
    doc.setSelection({holed});
    for (const char* w : {"Scale1D", "0,0,0", "1,0,0", "2,0,0"}) run.typed(w);
    CHECK(!run.active());
    ON_3dVector now = sizeOf(doc, holed);
    CHECK(std::abs(now.x - 2 * was.x) < 1e-6 && std::abs(now.y - was.y) < 1e-6);
    CHECK(doc.find(holed)->geometry->IsValid() && hasGenRecord(*doc.find(holed)->geometry));

    // The gumball's one-way scale, as the window applies it; and its copy.
    doc.setSelection({holed});
    CHECK(applyGumball(doc, ON_Xform::DiagonalTransformation(1, 0.5, 1), false) == 1);
    now = sizeOf(doc, holed);
    CHECK(std::abs(now.x - 2 * was.x) < 1e-6 && std::abs(now.y - 0.5 * was.y) < 1e-6);
    doc.setSelection({holed});
    CHECK(applyGumball(doc, ON_Xform::DiagonalTransformation(1, 3, 1), true) == 1);
    const ObjectId copy = shownLast(doc);
    CHECK(copy != holed && std::abs(sizeOf(doc, copy).y - 1.5 * was.y) < 1e-6 && doc.find(copy)->geometry->IsValid());

    // Opened again after the scaling: where it is now, the same faces.
    const ObjectId opened = membrane(doc, run, holed);
    CHECK(facesOf(doc, opened) == 396 && std::abs(sizeOf(doc, opened).x - 2 * was.x) < 1e-3 * was.x);
}

// The user, 2026-12-26: "用了subd的bridge，再点回Membrane 就会被细分一次". Their steps: a membrane, in edge mode two
// edges on one open rim and two on another, Bridge with its one segment, then Membrane: the bridge's two faces were
// half a grid cell long, so the net itself became the grid (twice as fine). On a membrane the SubD Bridge now makes
// whole cells (two faces long), says so, and Membrane keeps the grid.
TEST(membrane_again_5_the_subd_bridge_on_a_membrane)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), kFresh);
    // A hole of one cell, its middle and its rim.
    ON_3dPoint mid = ON_3dPoint::Origin;
    {
        const ON_SubD* s = ON_SubD::Cast(doc.find(first)->geometry.get());
        ON_SubDFaceIterator fit = s->FaceIterator();
        int k = 0;
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace(), ++k)
            if (k >= 216 && k < 220) mid += f->ControlNetCenterPoint() / 4;
    }
    deleteFour(doc, first);
    CHECK(facesOf(doc, first) == 396);
    // The hole's eight rim edges: the two with the least x and the two with the most (two opposite sides).
    std::vector<std::pair<double, int>> rim;
    {
        const ON_SubD* s = ON_SubD::Cast(doc.find(first)->geometry.get());
        ON_SubDEdgeIterator eit = s->EdgeIterator();
        int k = 0;
        for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge(), ++k) {
            if (e->FaceCount() != 1) continue;
            const ON_3dPoint m = (e->ControlNetPoint(0) + e->ControlNetPoint(1)) / 2;
            if (m.DistanceTo(mid) < 15) rim.push_back({m.x, k});
        }
    }
    CHECK(rim.size() == 8);
    if (rim.size() != 8) return;
    std::sort(rim.begin(), rim.end());
    std::string said;
    run.onMessage([&](const std::string& line) { said += line + "\n"; });
    const std::string id = "#" + std::to_string(first) + "/e";
    run.typed("SubDModeEdge");
    run.typed("SelID " + id + std::to_string(rim[0].second) + "+" + id + std::to_string(rim[1].second) + "+" + id + std::to_string(rim[6].second) + "+" + id + std::to_string(rim[7].second));
    run.start("Bridge", "Segments=1");  // its one segment, whatever a test before left it at (it is remembered)
    for (int i = 0; i < 3 && run.active(); ++i) {  // asked first (a membrane): Convert; then its segments: Enter
        bool asks = false;
        for (const auto& o : run.prompt().options) asks = asks || o.name == "Convert";
        run.typed(asks ? std::string("Convert") : std::string());
    }
    if (said.find("bridging the open edges") == std::string::npos) run.start("Bridge", "Segments=1"), run.typed(std::string());
    run.typed("SubDModeObject");
    CHECK(!run.active());
    if (said.find("4 faces bridging the open edges") == std::string::npos) std::printf("  said: %s\n", said.c_str());
    CHECK(said.find("4 faces bridging the open edges") != std::string::npos);  // two faces long, not one
    CHECK(said.find("It is a membrane: the bridge is 2 faces long, not 1") != std::string::npos);
    CHECK(facesOf(doc, first) == 400);
    // Membrane on it: the grid of 100 cells again, the faces as they are.
    said.clear();
    doc.setSelection({first});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "ResultDensity") == "2" && option(run, "Density") == "8");
    CHECK(said.find("its grid is found again (100 cells)") != std::string::npos);
    run.typed(std::string());
    const ObjectId second = shownLast(doc);
    CHECK(facesOf(doc, second) == 400);
    CHECK(membraneOfRecord(*genRecordOf(*doc.find(second)->geometry)).faces.size() == 100);
}

// The user, 2026-12-26 ("从 0 开始"): a membrane edited by hand and given to Membrane again is not drawn together once
// more as it is taken. Elasticity starts at 0 there (the cloth as large as the net: nothing pulls), so it keeps the
// shape it was given; the slider draws it together from there. Typed, an Elasticity is taken; and what the next coarse
// mesh starts with is the Elasticity that was remembered, not the 0.
TEST(membrane_again_6_an_edited_membrane_starts_with_elasticity_0)
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId first = membrane(doc, run, plane(doc, run), {"Output=SubD", "Density=8", "ResultDensity=2", "Thickness=0", "KeepObject=No", "Elasticity=40"});
    CHECK(facesOf(doc, first) == 400);
    // Edited by hand: a bump raised in the middle, points near one corner pushed aside (the Convert answer leaves a
    // plain SubD that still knows its net).
    const std::vector<ON_3dPoint> made = subdControlPoints(*ON_SubD::Cast(doc.find(first)->geometry.get()));
    std::vector<ON_3dPoint> edited = made;
    int raised = 0;
    for (ON_3dPoint& q : edited) {
        const double d = q.DistanceTo(ON_3dPoint(50, 100, 0));
        if (d < 35) q.z += 30 * (1 - d / 35) * (1 - d / 35), ++raised;
        if (q.DistanceTo(ON_3dPoint(25, 40, 0)) < 12) q.x += 4, q.z -= 6, ++raised;
    }
    CHECK(raised > 20);
    auto put = [&](ObjectId id) {
        std::unique_ptr<ON_Geometry> g(subdWithControlPoints(*ON_SubD::Cast(doc.find(id)->geometry.get()), edited).release());
        CHECK(bool(g));
        if (!g) return;
        leaveMembraneNet(*g);
        doc.replace(id, *g);
    };
    auto farthest = [&](ObjectId id) {
        const std::vector<ON_3dPoint> now = subdControlPoints(*ON_SubD::Cast(doc.find(id)->geometry.get()));
        if (now.size() != edited.size()) return 1e9;
        double most = 0;  // (each point against the nearest: the points need not come in the same order)
        for (const ON_3dPoint& q : edited) {
            double best = 1e9;
            for (const ON_3dPoint& w : now) best = std::min(best, w.DistanceTo(q));
            most = std::max(most, best);
        }
        return most;
    };
    put(first);
    CHECK(membraneNetOf(*doc.find(first)->geometry).has_value());

    // Membrane on it: Elasticity shows 0, it says so, and what Enter makes is the shape as it was edited.
    std::string said;
    run.onMessage([&](const std::string& line) { said += line + "\n"; });
    doc.setSelection({first});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "Elasticity") == "0");
    CHECK(said.find("Elasticity and EdgeTightness start at 0") != std::string::npos);
    run.typed(std::string());
    const ObjectId kept = shownLast(doc);
    CHECK(kept != first && facesOf(doc, kept) == 400);
    const double off = farthest(kept);
    std::printf("    an edited membrane taken again with Elasticity 0: its points at most %.3g from where they were put\n", off);
    CHECK(off < 1e-6);

    // While it is shaped the cloth is the smooth surface the edited SubD shows, not the net its points make (which
    // stands higher over the bump): seen in the tool it looks as it did.
    {
        const MembraneShape cloth = relaxMembrane(membraneOfRecord(*genRecordOf(*doc.find(kept)->geometry)));
        const ON_Mesh smooth = subdSurfaceMesh(*ON_SubD::Cast(doc.find(kept)->geometry.get()), 3);
        double clothTop = -1e9, smoothTop = -1e9, netTop = -1e9;
        for (const ON_3dPoint& q : cloth.x) clothTop = std::max(clothTop, q.z);
        for (int i = 0; i < smooth.VertexCount(); ++i) smoothTop = std::max(smoothTop, double(smooth.Vertex(i).z));
        for (const ON_3dPoint& q : edited) netTop = std::max(netTop, q.z);
        std::printf("    the bump's top: the net's %.2f, the smooth surface's %.2f, the cloth's in the tool %.2f\n", netTop, smoothTop, clothTop);
        CHECK(cloth.x.size() == 81 * 81 && netTop - smoothTop > 3 && std::abs(clothTop - smoothTop) < 0.6);
    }

    // The membrane it made, opened again as a membrane (a double click) and left as it is: still that shape.
    const ObjectId opened = membrane(doc, run, kept);
    CHECK(facesOf(doc, opened) == 400);
    const double offOpened = farthest(opened);
    std::printf("    opened again as a membrane and left: at most %.3g\n", offOpened);
    CHECK(offOpened < 1e-6);

    // Raised a little it is drawn together a little, raised more, more: the points move from where they were put.
    put(opened);
    const ObjectId little = membrane(doc, run, opened, {"Elasticity=5"});
    const double pulledLittle = farthest(little);
    std::printf("    with Elasticity=5 typed: at most %.3g from where they were put\n", pulledLittle);
    CHECK(pulledLittle > 1e-3);
    put(little);
    const ObjectId kept2 = little;
    said.clear();
    const ObjectId drawn = membrane(doc, run, kept2, {"Elasticity=40"});
    const double pulled = farthest(drawn);
    std::printf("    the same with Elasticity=40 typed: at most %.3g from where they were put\n", pulled);
    CHECK(pulled > 1 && pulled > pulledLittle);

    // The next coarse mesh starts with the Elasticity remembered (40), not with 0.
    put(drawn);
    membrane(doc, run, drawn);  // an edited one once more: 0 again, not the 40 typed for the last
    doc.setSelection({plane(doc, run, "300,0,0", "400,200,0")});
    run.typed("Membrane");
    CHECK(run.active() && option(run, "Elasticity") == "40");
    run.typed(std::string());
}

// The same for the other ways a membrane comes back: four faces a grid cell each way (the grid found again twice), a
// face taken out on its own (the grid not found again: the net is the grid), and a mesh result (the cloth itself).
TEST(membrane_again_7_the_shape_kept_however_it_comes_back)
{
    auto pointsOf = [](const ON_Geometry& g) {
        std::vector<ON_3dPoint> p;
        if (const ON_SubD* s = ON_SubD::Cast(&g)) return subdControlPoints(*s);
        if (const ON_Mesh* m = ON_Mesh::Cast(&g))
            for (int i = 0; i < m->VertexCount(); ++i) p.push_back(m->Vertex(i));
        return p;
    };
    auto bump = [](ON_3dPoint q) {
        const double d = q.DistanceTo(ON_3dPoint(50, 100, 0));
        if (d < 35) q.z += 30 * (1 - d / 35) * (1 - d / 35);
        if (q.DistanceTo(ON_3dPoint(25, 40, 0)) < 12) q.x += 4, q.z -= 6;
        return q;
    };
    struct Case {
        const char* name;
        std::initializer_list<const char*> typed;
        int faces;
        bool takeOne;
        double tolerance;
    };
    const Case cases[] = {
        {"four faces a grid cell each way", {"Output=SubD", "Density=8", "ResultDensity=4", "Thickness=0", "KeepObject=No", "Elasticity=40"}, 1600, false, 1e-6},
        {"a face taken out on its own", {"Output=SubD", "Density=8", "ResultDensity=2", "Thickness=0", "KeepObject=No", "Elasticity=40"}, 400, true, 1e-6},
        {"a mesh result", {"Output=Mesh", "Density=8", "Thickness=0", "KeepObject=No", "Elasticity=40"}, 6400, false, 2e-4},
    };
    for (const Case& c : cases) {
        Document doc;
        CommandRunner run(doc);
        const ObjectId first = membrane(doc, run, plane(doc, run), c.typed);
        CHECK(facesOf(doc, first) == c.faces);
        std::unique_ptr<ON_Geometry> g(doc.find(first)->geometry->Duplicate());
        if (c.takeOne) {
            ON_SubD* s = ON_SubD::Cast(g.get());
            ON_SubDFaceIterator fit = s->FaceIterator();
            const ON_SubDFace* f = fit.FirstFace();
            for (int k = 0; f && k < 216; ++k) f = fit.NextFace();
            ON_SubDComponentPtr del = ON_SubDComponentPtr::Create(f);
            s->DeleteComponents(&del, 1, false);
            s->UpdateAllTagsAndSectorCoefficients(true);
        }
        std::vector<ON_3dPoint> edited = pointsOf(*g);
        for (ON_3dPoint& q : edited) q = bump(q);
        if (ON_SubD* s = ON_SubD::Cast(g.get())) {
            g.reset(subdWithControlPoints(*s, edited).release());
        } else if (ON_Mesh* m = ON_Mesh::Cast(g.get())) {
            for (int i = 0; i < m->VertexCount(); ++i) m->SetVertex(i, edited[size_t(i)]);
            edited = pointsOf(*m);  // (as a mesh keeps them)
        }
        CHECK(bool(g));
        if (!g) continue;
        leaveMembraneNet(*g);
        doc.replace(first, *g);
        doc.setSelection({first});
        run.typed("Membrane");
        CHECK(run.active() && option(run, "Elasticity") == "0" && option(run, "EdgeTightness") == "0");
        run.typed(std::string());
        const ObjectId kept = shownLast(doc);
        CHECK(kept != first && facesOf(doc, kept) == c.faces - (c.takeOne ? 1 : 0));
        const std::vector<ON_3dPoint> now = pointsOf(*doc.find(kept)->geometry);
        CHECK(now.size() == edited.size());
        // Each point against the nearest (they need not come in the same order).
        std::vector<ON_3dPoint> sorted = now;
        std::sort(sorted.begin(), sorted.end(), [](const ON_3dPoint& a, const ON_3dPoint& b) { return a.x < b.x; });
        double most = 0;
        for (const ON_3dPoint& q : edited) {
            double best = 1e9;
            auto at = std::lower_bound(sorted.begin(), sorted.end(), q.x - 1.0, [](const ON_3dPoint& a, double x) { return a.x < x; });
            for (; at != sorted.end() && at->x <= q.x + 1.0; ++at) best = std::min(best, at->DistanceTo(q));
            most = std::max(most, best);
        }
        std::printf("    %s: taken again with Elasticity 0, its points at most %.3g from where they were put\n", c.name, most);
        CHECK(most < c.tolerance);
        if (std::string(c.name) == "a mesh result") membrane(doc, run, plane(doc, run, "300,0,0", "400,200,0"), {"Output=SubD"});  // (Output is remembered)
    }
}

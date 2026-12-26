// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptMark / SculptEvaluate (docs/commands/sculpt_ai.md, card SCULPT-AI-B): what changed on an object since a mark,
// or against another object: signed distances, volume added and taken apart, the places, the outlines.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/SculptEvaluate.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    std::string line(const char* text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
};

// A closed slab: top at z = 0 over [-half, half]^2 in n x n quads, bottom at z = -thick, sides between the rims.
ON_Mesh slab(double half, int n, double thick)
{
    ON_Mesh m;
    const int row = n + 1;
    for (int layer = 0; layer < 2; ++layer)
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(-half + 2 * half * i / n, -half + 2 * half * j / n, layer ? -thick : 0));
    auto at = [&](int layer, int i, int j) { return layer * row * row + i + j * row; };
    auto quad = [&](int a, int b, int c, int d) {
        ON_MeshFace f;
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d;
        m.m_F.Append(f);
    };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            quad(at(0, i, j), at(0, i + 1, j), at(0, i + 1, j + 1), at(0, i, j + 1));
            quad(at(1, i, j), at(1, i, j + 1), at(1, i + 1, j + 1), at(1, i + 1, j));
        }
    for (int i = 0; i < n; ++i) {
        quad(at(0, i + 1, 0), at(0, i, 0), at(1, i, 0), at(1, i + 1, 0));
        quad(at(0, i, n), at(0, i + 1, n), at(1, i + 1, n), at(1, i, n));
        quad(at(0, 0, i), at(0, 0, i + 1), at(1, 0, i + 1), at(1, 0, i));
        quad(at(0, n, i + 1), at(0, n, i), at(1, n, i), at(1, n, i + 1));
    }
    m.ComputeVertexNormals();
    return m;
}

// The top's points within `r` of (cx, cy) moved by dz.
ON_Mesh pushed(ON_Mesh m, double cx, double cy, double r, double dz)
{
    for (int i = 0; i < m.VertexCount(); ++i) {
        ON_3dPoint p = m.Vertex(i);
        if (std::abs(p.z) < 1e-9 && std::hypot(p.x - cx, p.y - cy) <= r) m.SetVertex(i, ON_3dPoint(p.x, p.y, p.z + dz));
    }
    m.ComputeVertexNormals();
    return m;
}

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

}  // namespace

TEST(sculpt_evaluate_1_a_bump_of_known_size)
{
    const ON_Mesh before = slab(10, 40, 4);            // cells 0.5 x 0.5
    const ON_Mesh after = pushed(before, 0, 0, 3, 1);  // a disc of radius 3 raised by 1
    const dn::SculptEvaluation e = dn::sculptEvaluate(before, after, 0.001);
    std::printf("%s\n", dn::sculptEvaluationText(e, "mark \"flat\"").c_str());
    CHECK(e.ok);
    CHECK(e.samePoints);
    CHECK(e.moved > 100 && e.moved < e.points);
    CHECK(near(e.maxOut, 1, 1e-9) && e.maxIn == 0);
    CHECK(near(e.mean, 1, 1e-9) && near(e.median, 1, 1e-9));
    CHECK(near(e.outShare, 1, 1e-9) && e.inShare == 0);
    CHECK(e.sideways < 1e-9);
    // Volume: a disc of radius 3 by 1 is 28.27; on this grid the raised points stand for a little more or less.
    CHECK(near(e.added, ON_PI * 9, 3.0));
    CHECK(e.taken == 0);
    CHECK(e.volumes && near(e.volumeBefore, 20 * 20 * 4, 1e-6));
    CHECK(near(e.volumeAfter - e.volumeBefore, e.added, 0.15 * e.added));  // the rim's slope is half counted either way
    CHECK(e.regionCount == 1 && e.regions.size() == 1);
    if (!e.regions.empty()) {
        const auto& r = e.regions[0];
        CHECK(r.out && near(r.peak, 1, 1e-9));
        CHECK(near(r.centre.x, 0, 0.05) && near(r.centre.y, 0, 0.05) && near(r.centre.z, 1, 1e-6));
        CHECK(near(r.size.x, 6, 0.51) && near(r.size.y, 6, 0.51));
        CHECK(near(r.volume, e.added, 1e-9));
    }
    // Outlines: seen from the front and the right it is 1 higher and a little larger; from the top the same.
    CHECK(std::string(e.outlines[0].view) == "Top" && near(e.outlines[0].areaAfter, e.outlines[0].areaBefore, 1e-9));
    CHECK(near(e.outlines[0].areaBefore, 400, 400 * 0.02));
    CHECK(near(e.outlines[1].heightAfter - e.outlines[1].heightBefore, 1, 1e-9) && near(e.outlines[1].widthAfter, 20, 1e-9));
    CHECK(near(e.outlines[1].areaAfter - e.outlines[1].areaBefore, 6, 1.0));  // 6 wide, 1 high
    CHECK(near(e.outlines[2].areaAfter - e.outlines[2].areaBefore, 6, 1.0));
    CHECK(near(e.boxMax.z, 1, 1e-9) && e.boxMin.IsZero());
    CHECK(int(e.at.size()) == e.points && e.distance.size() == e.at.size() && !e.faces.empty());
}

TEST(sculpt_evaluate_2_out_and_in_are_told_apart)
{
    const ON_Mesh before = slab(10, 40, 4);
    const ON_Mesh after = pushed(pushed(before, -4, 0, 3, 1), 6, 6, 2, -0.5);
    const dn::SculptEvaluation e = dn::sculptEvaluate(before, after, 0.001);
    std::printf("%s\n", dn::sculptEvaluationText(e, "mark \"flat\"").c_str());
    CHECK(e.ok && e.regionCount == 2 && e.regions.size() == 2);
    CHECK(near(e.maxOut, 1, 1e-9) && near(e.maxIn, -0.5, 1e-9));
    CHECK(e.added > 20 && e.taken > 3 && e.taken < 9);
    CHECK(near(e.added - e.taken, e.volumeAfter - e.volumeBefore, 0.2 * e.added));
    if (e.regions.size() == 2) {
        CHECK(e.regions[0].out && !e.regions[1].out);  // the larger first
        CHECK(near(e.regions[0].centre.x, -4, 0.05) && near(e.regions[1].centre.x, 6, 0.3) && near(e.regions[1].centre.y, 6, 0.3));
        CHECK(near(e.regions[1].peak, -0.5, 1e-9));
    }
    CHECK(e.outShare > 0.5 && e.inShare > 0.05 && near(e.outShare + e.inShare, 1, 1e-9));
    // Nothing moved: said so.
    const dn::SculptEvaluation same = dn::sculptEvaluate(before, before, 0.001);
    CHECK(same.ok && same.moved == 0 && same.regionCount == 0 && same.added == 0);
    CHECK(dn::sculptEvaluationText(same, "mark \"flat\"").find("nothing moved") != std::string::npos);
}

TEST(sculpt_evaluate_3_other_points_and_faces)
{
    // The same change measured with a finer mesh after (a remesh): nearest places, signed by the earlier normals.
    const ON_Mesh before = slab(10, 40, 4);
    const ON_Mesh after = pushed(pushed(slab(10, 80, 4), 0, 0, 3, 1), 6, 6, 2, -0.5);
    const dn::SculptEvaluation e = dn::sculptEvaluate(before, after, 0.001);
    std::printf("%s\n", dn::sculptEvaluationText(e, "object 2").c_str());
    CHECK(e.ok && !e.samePoints);
    CHECK(near(e.maxOut, 1, 1e-6) && near(e.maxIn, -0.5, 1e-6));
    CHECK(near(e.added, ON_PI * 9, 3.0) && near(e.taken, ON_PI * 4 * 0.5, 1.5));
    CHECK(e.regionCount == 2);
    bool noted = false;
    for (const auto& n : e.notes) noted = noted || n.find("not the same as before") != std::string::npos;
    CHECK(noted);
    // A curve cannot be measured.
    const ON_LineCurve c(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
    CHECK(!dn::sculptEvaluate(c, after, 0.001).ok);
}

TEST(sculpt_evaluate_4_the_commands)
{
    Session s;
    const auto id = s.doc.add(slab(10, 40, 4));
    const int steps = s.doc.undoCount();
    std::string t = s.line(("SculptEvaluate Id=" + std::to_string(id)).c_str());
    CHECK(t.find("has no mark") != std::string::npos);
    t = s.line(("SculptMark Id=" + std::to_string(id) + " Name=blockin").c_str());
    std::printf("%s", t.c_str());
    CHECK(t.find("marked as \"blockin\"") != std::string::npos);
    CHECK(s.doc.undoCount() == steps);  // a mark changes nothing
    // The object changes (any way: here its geometry is replaced).
    s.doc.replace(id, pushed(*ON_Mesh::Cast(s.doc.find(id)->geometry.get()), 0, 0, 3, 1));
    t = s.line(("SculptEvaluate Id=" + std::to_string(id) + " Since=blockin").c_str());
    std::printf("%s", t.c_str());
    CHECK(t.find("since mark \"blockin\"") != std::string::npos && t.find("max +1.00") != std::string::npos);
    CHECK(t.find("1. out +1.00") != std::string::npos && t.find("Front: 20.00 x 4.00 -> 20.00 x 5.00") != std::string::npos);
    CHECK(dn::lastSculptEvaluate().id == id && dn::lastSculptEvaluate().evaluation.regionCount == 1);
    // With the selection and the newest mark.
    s.doc.select({id});
    t = s.line("SculptEvaluate");
    CHECK(t.find("since mark \"blockin\"") != std::string::npos);
    t = s.line("SculptMark List=Yes");
    CHECK(t.find("blockin: object " + std::to_string(id) + ", changed since") != std::string::npos);
    // Against another object.
    const auto other = s.doc.add(slab(10, 40, 4));
    t = s.line(("SculptEvaluate Id=" + std::to_string(id) + " Against=" + std::to_string(other)).c_str());
    CHECK(t.find("since object " + std::to_string(other)) != std::string::npos && t.find("max +1.00") != std::string::npos);
    t = s.line(("SculptEvaluate Id=" + std::to_string(id) + " Against=" + std::to_string(id)).c_str());
    CHECK(t.find("not the object itself") != std::string::npos);
    t = s.line(("SculptEvaluate Id=" + std::to_string(id) + " Since=nosuch").c_str());
    CHECK(t.find("has no mark \"nosuch\" (its marks: blockin)") != std::string::npos);
    t = s.line("SculptEvaluate Id=999");
    CHECK(t.find("no object with id 999") != std::string::npos);
    t = s.line("SculptMark Depth=3");
    CHECK(t.find("is not an option of SculptMark") != std::string::npos);
    // At most 8 marks: the oldest goes.
    for (int i = 0; i < 8; ++i) t = s.line(("SculptMark Id=" + std::to_string(id) + " Name=m" + std::to_string(i)).c_str());
    CHECK(t.find("The oldest mark") != std::string::npos);
    CHECK(dn::sculptMarksOf(s.doc).size() == 8);
    CHECK(!dn::sculptFindMark(s.doc, id, "blockin"));
    t = s.line(("SculptMark Id=" + std::to_string(id) + " Name=m7 Drop=Yes").c_str());
    CHECK(t.find("dropped mark \"m7\"") != std::string::npos && dn::sculptMarksOf(s.doc).size() == 7);
    // A mark of an object that is gone goes with it.
    s.doc.remove(id);
    CHECK(dn::sculptMarksOf(s.doc).empty());
    CHECK(s.doc.undoCount() >= steps);
}

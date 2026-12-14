// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DraftAngleAnalysis, DraftAngleAnalysisOff (docs/commands/draft_angle.md, section 5).
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <set>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DraftAngle.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
// A box from (0,0,0) to (10,10,10) with its top edges moved in by `in` on every side (out when negative).
std::shared_ptr<const ON_Geometry> frustum(double in)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0),
                       P(in, in, 10), P(10 - in, in, 10), P(10 - in, 10 - in, 10), P(in, 10 - in, 10)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}
// The draft angles found at the mesh's vertices, rounded to a hundredth of a degree.
std::set<long> angles(const std::shared_ptr<const ON_Geometry>& g, const ON_3dVector& pull)
{
    std::set<long> out;
    const auto m = dn::draftMesh(g);
    if (m)
        for (const auto& n : m->normals) out.insert(std::lround(100 * dn::draftAngle(n, pull)));
    return out;
}
ON_Mesh meshBox()
{
    // Each face its own four corners, so each corner has that face's normal.
    ON_Mesh m(6, 24, true, false);
    const ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};  // outward
    for (const auto& q : f) {
        const int base = m.VertexCount();
        for (int k = 0; k < 4; ++k) m.SetVertex(base + k, c[q[k]]);
        m.SetQuad(m.FaceCount(), base, base + 1, base + 2, base + 3);
    }
    m.ComputeVertexNormals();
    return m;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};
}  // namespace

TEST(draft_angle_1_7_values)
{
    const ON_3dVector z = ON_3dVector::ZAxis;
    // 1: a box: top 90, sides 0, bottom -90.
    CHECK(angles(frustum(0), z) == (std::set<long>{-9000, 0, 9000}));
    // 2: sides leaning in 5° going up: 5°.
    const double in5 = 10 * std::tan(5 * ON_PI / 180);
    CHECK(angles(frustum(in5), z) == (std::set<long>{-9000, 500, 9000}));
    // 3: leaning out (an undercut): -5°.
    CHECK(angles(frustum(-in5), z) == (std::set<long>{-9000, -500, 9000}));
    // 4: a ball: asin of the height over the radius at every vertex, top 90.
    const std::shared_ptr<const ON_Geometry> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const auto bm = dn::draftMesh(ball);
    double worst = 0, top = -90;
    for (size_t i = 0; i < bm->vertices.size(); ++i) {
        const double a = dn::draftAngle(bm->normals[i], z);
        worst = std::max(worst, std::abs(a - std::asin(std::clamp(bm->vertices[i].z / 5, -1.0, 1.0)) * 180 / ON_PI));
        top = std::max(top, a);
    }
    CHECK(worst < 0.01 && top > 89.99);
    // 5: the other way: top -90, bottom 90.
    CHECK(angles(frustum(0), -z) == (std::set<long>{-9000, 0, 9000}));
    // 6: along x: only the +x side at 90.
    CHECK(angles(frustum(0), ON_3dVector::XAxis) == (std::set<long>{-9000, 0, 9000}));
    // 7: a mesh box: the same.
    const std::shared_ptr<const ON_Geometry> mb(new ON_Mesh(meshBox()));
    CHECK(angles(mb, z) == (std::set<long>{-9000, 0, 9000}));
    // The colours: red below, yellow half way, green above.
    float c[3];
    dn::draftColour(-5, 0, 3, c);
    CHECK(c[0] > 0.8f && c[1] < 0.2f);
    dn::draftColour(1.5, 0, 3, c);
    CHECK(c[0] > 0.9f && c[1] > 0.9f && c[2] < 0.1f);
    dn::draftColour(10, 0, 3, c);
    CHECK(c[1] > 0.7f && c[0] < 0.2f);
}

TEST(draft_angle_command_8_9)
{
    Session s;
    const auto box = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}.data())));
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(1, 1)));
    const bool couldUndo = s.doc.canUndo();
    // 8: zebra on first, then draft angle: the zebra goes.
    s.doc.setZebra(box, true);
    s.doc.setSelection({box, line});
    s.run.typed("DraftAngleAnalysis");
    CHECK(s.doc.draftAngleAnalysis(box) && !s.doc.zebra(box) && !s.doc.draftAngleAnalysis(line));
    CHECK(has(s.said, "Draft angle colours on for 1 object.") && has(s.said, "1 object skipped") && has(s.said, "Pull direction (0, 0, 1) (CPlaneZ)"));
    CHECK(has(s.said, "red below 0°, green above 3°"));
    // Options: Flip and Max, applied to what is shown on Enter.
    s.said.clear();
    s.run.typed("DraftAngleAnalysis");
    s.run.typed("Flip");
    s.run.typed("Max");
    s.run.typed("10");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.draftDirection().z < -0.99 && s.doc.draftMax() == 10);
    // Remembered next time; Pick two points along x (options first, then the objects: selected ones turn on at once).
    s.doc.clearSelection();
    s.run.typed("DraftAngleAnalysis");
    CHECK(s.run.active());
    s.run.typed("Pick");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.input(dn::Input::picked(P(5, 0, 0)));
    s.doc.setSelection({box});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.draftDirection().x < -0.99);  // still flipped
    s.run.typed("DraftAngleAnalysis");
    s.run.typed("Flip");
    s.run.input(dn::Input::enter());
    CHECK(s.doc.draftDirection().x > 0.99);
    // Curvature colours on take the draft angle off.
    s.doc.setCurvatureAnalysis(box, true);
    CHECK(!s.doc.draftAngleAnalysis(box));
    s.doc.setDraftAngleAnalysis(box, true);
    CHECK(!s.doc.curvatureAnalysis(box));
    // 9: Off: all gone, nothing in the undo history.
    s.run.typed("DraftAngleAnalysisOff");
    CHECK(!s.doc.anyDraftAngleAnalysis() && s.doc.canUndo() == couldUndo);
    // Back to the defaults for the other tests.
    s.doc.clearSelection();
    s.run.typed("DraftAngleAnalysis");
    s.run.typed("CPlaneZ");
    s.run.typed("Max");
    s.run.typed("3");
    s.doc.setSelection({box});
    s.run.input(dn::Input::enter());
    s.run.typed("DraftAngleAnalysisOff");
}

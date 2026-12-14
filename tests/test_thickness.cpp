// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ThicknessAnalysis, ThicknessAnalysisOff (docs/commands/thickness.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Thickness.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
ON_Brep* boxOf(const ON_3dPoint c[8]) { return ON_BrepBox(c); }
std::shared_ptr<const ON_Geometry> box(double x, double y, double z, double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(x, y, z), P(x + sx, y, z), P(x + sx, y + sy, z), P(x, y + sy, z),
                       P(x, y, z + sz), P(x + sx, y, z + sz), P(x + sx, y + sy, z + sz), P(x, y + sy, z + sz)};
    return std::shared_ptr<const ON_Geometry>(boxOf(c));
}
// The thickness at the vertices whose normal is along `axis` (0 x, 1 y, 2 z; either way): its least and most.
std::pair<double, double> along(const dn::ThicknessMesh& t, int axis)
{
    double lo = 1e300, hi = -1e300;
    for (size_t i = 0; i < t.thickness.size(); ++i)
        if (std::abs(t.mesh->normals[i][axis]) > 0.999 && std::isfinite(t.thickness[i]))
            lo = std::min(lo, t.thickness[i]), hi = std::max(hi, t.thickness[i]);
    return {lo, hi};
}
bool near(double a, double b, double e = 1e-9) { return std::abs(a - b) <= e; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};
}  // namespace

TEST(thickness_1_4_7_values)
{
    // 1: a box 10 x 20 x 30: each face across to the one facing it.
    const auto b = dn::cachedThicknessMesh(box(0, 0, 0, 10, 20, 30));
    CHECK(b != nullptr);
    if (b) {
        const auto x = along(*b, 0), y = along(*b, 1), z = along(*b, 2);
        CHECK(near(x.first, 10) && near(x.second, 10) && near(y.first, 20) && near(y.second, 20) && near(z.first, 30) && near(z.second, 30));
    }
    // 2: a hollow box, walls 2 thick (a box 20 across with a box 16 across taken out of its middle).
    ON_Brep hollow(*ON_Brep::Cast(box(0, 0, 0, 20, 20, 20).get()));
    ON_Brep inner(*ON_Brep::Cast(box(2, 2, 2, 16, 16, 16).get()));
    inner.Flip();
    hollow.Append(inner);
    CHECK(hollow.IsSolid());
    const auto h = dn::cachedThicknessMesh(std::make_shared<const ON_Brep>(hollow));
    CHECK(h != nullptr);
    if (h) {
        // Most of each wall reads 2; a band as wide as the wall along the outer corners runs down the solid corner instead.
        const auto z = along(*h, 2);
        size_t two = 0, all = 0;
        for (size_t i = 0; i < h->thickness.size(); ++i)
            if (std::abs(h->mesh->normals[i].z) > 0.999) {
                ++all;
                two += near(h->thickness[i], 2, 1e-9);
            }
        CHECK(near(z.first, 2) && all > 0 && double(two) / double(all) > 0.6);
    }
    // 3: a ball of radius 5: 10 everywhere (as near as its mesh is).
    const auto ball = dn::cachedThicknessMesh(std::shared_ptr<const ON_Geometry>(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5))));
    CHECK(ball != nullptr);
    if (ball) {
        double lo = 1e300, hi = 0;
        for (double t : ball->thickness)
            if (std::isfinite(t)) lo = std::min(lo, t), hi = std::max(hi, t);
        CHECK(lo > 9.95 && hi < 10.001);
    }
    // 4: a wedge 1 thick at x = 0 and 4 at x = 10: its bottom from 1 to 4.
    ON_3dPoint w[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 1), P(10, 0, 4), P(10, 10, 4), P(0, 10, 1)};
    const auto wedge = dn::cachedThicknessMesh(std::shared_ptr<const ON_Geometry>(ON_BrepBox(w)));
    CHECK(wedge != nullptr);
    if (wedge) {
        double lo = 1e300, hi = 0;
        for (size_t i = 0; i < wedge->thickness.size(); ++i)
            if (wedge->mesh->normals[i].z < -0.999) lo = std::min(lo, wedge->thickness[i]), hi = std::max(hi, wedge->thickness[i]);
        CHECK(near(lo, 1, 1e-6) && near(hi, 4, 1e-6));
    }
    // 7: a mesh box: the same as the polysurface's.
    ON_Mesh m(6, 24, true, false);
    const ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 20, 0), P(0, 20, 0), P(0, 0, 30), P(10, 0, 30), P(10, 20, 30), P(0, 20, 30)};
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : f) {
        const int base = m.VertexCount();
        for (int k = 0; k < 4; ++k) m.SetVertex(base + k, c[q[k]]);
        m.SetQuad(m.FaceCount(), base, base + 1, base + 2, base + 3);
    }
    m.ComputeVertexNormals();
    const auto mb = dn::cachedThicknessMesh(std::make_shared<const ON_Mesh>(m));
    CHECK(mb != nullptr);
    if (mb) CHECK(near(along(*mb, 0).first, 10) && near(along(*mb, 1).first, 20) && near(along(*mb, 2).second, 30));
    // The colours: red when thin, blue when thick.
    float rgb[3];
    dn::thicknessColour(0.5, 1, 5, rgb);
    CHECK(rgb[0] > 0.9f && rgb[2] < 0.1f);
    dn::thicknessColour(9, 1, 5, rgb);
    CHECK(rgb[2] > 0.9f && rgb[0] < 0.1f);
}

TEST(thickness_5_6_8_9_command)
{
    Session s;
    const auto b = s.doc.add(*box(0, 0, 0, 10, 20, 30));
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 5), true);
    ps->SetExtents(1, ON_Interval(0, 5), true);
    std::unique_ptr<ON_Brep> pb(ON_Brep::New());
    ON_Surface* sp = ps;
    pb->Create(sp);
    const auto open = s.doc.add(*pb);
    const bool couldUndo = s.doc.canUndo();
    // 6: the open surface skipped; the box on, with the figures.
    s.doc.setSelection({b, open});
    s.run.typed("ThicknessAnalysis");
    CHECK(s.doc.thicknessAnalysis(b) && !s.doc.thicknessAnalysis(open));
    CHECK(has(s.said, "1 object skipped: not closed") && has(s.said, "Thickness from 10.00 mm to 30.00 mm; 0 % of the surface thinner than 1."));
    // 5: AutoRange: the range from the object.
    s.doc.clearSelection();
    s.run.typed("ThicknessAnalysis");
    s.run.typed("AutoRange");
    s.run.input(dn::Input::enter());
    CHECK(near(s.doc.thicknessMin(), 10, 1e-9) && near(s.doc.thicknessMax(), 30, 1e-9));
    // 8: draft angle colours on take the thickness off, and the other way round.
    s.doc.setDraftAngleAnalysis(b, true);
    CHECK(!s.doc.thicknessAnalysis(b));
    s.doc.setThicknessAnalysis(b, true);
    CHECK(!s.doc.draftAngleAnalysis(b));
    // 9: Off: gone, nothing in the undo history.
    s.run.typed("ThicknessAnalysisOff");
    CHECK(!s.doc.anyThicknessAnalysis() && s.doc.canUndo() == couldUndo);
    // Back to the defaults for the other tests.
    s.doc.setSelection({b});
    s.run.typed("ThicknessAnalysis");
    s.doc.clearSelection();
    s.run.typed("ThicknessAnalysis");
    s.run.typed("Min");
    s.run.typed("1");
    s.run.typed("Max");
    s.run.typed("5");
    s.run.input(dn::Input::enter());
    s.run.typed("ThicknessAnalysisOff");
}

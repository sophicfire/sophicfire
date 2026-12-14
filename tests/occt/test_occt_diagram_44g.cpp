// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44G (docs/commands/diagram.md, section 15.3): a storyboard step that pressed a wing down is drawn as the grammar's
// press: the part taken off red dashes and pale red, a fat black arrow down onto the new roof, what is left not red. What
// was taken off is found with the solid boolean the app installs (OCCT: the pressed wing shares three outer faces with
// what is left, which DNURBS's own boolean does not take). Built only with OCCT.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/DiagramStoryboard.h"
#include "core/Document.h"
#include "core/RoundSolids.h"
#include "core/Storyboard.h"
#include "occt/OcctStretch.h"
#include "testing.h"

namespace {
std::unique_ptr<ON_Brep> box44(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                       ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int roles44(const dn::DiagramStep& s, const std::string& role)
{
    return int(std::count_if(s.objects.begin(), s.objects.end(), [&](const dn::DiagramObject& o) { return o.role == role; }));
}
}  // namespace

TEST(occt_diagram44g_press_step)
{
    dn::occt::installDirectEdit();
    dn::Document doc;
    std::vector<dn::FrameCheckpoint> cps;
    cps.push_back(dn::board::checkpointNow(doc));
    const dn::ObjectId mass = doc.add(*box44(0, 0, 0, 60, 40, 18));
    cps.push_back(dn::board::checkpointNow(doc));
    {
        const dn::Object* m = doc.find(mass);
        auto cutter = box44(-1, -1, 6, 62, 13, 20);  // the south wing lowered to 6
        dn::BooleanResult r = dn::booleanSolids(*ON_Brep::Cast(m->geometry.get()), *cutter, dn::BooleanOp::Difference, 1e-6);
        CHECK(r.error.empty() && r.breps.size() == 1);
        doc.remove(mass);
        if (!r.breps.empty()) doc.add(*r.breps.front());
    }
    cps.push_back(dn::board::checkpointNow(doc));
    const auto steps = dn::diagramStepsFromFrames({{"EXTRUDE  挤出", "", &cps[0], &cps[1]}, {"PRESS  压低南翼", "", &cps[1], &cps[2]}}, 1e-6);
    CHECK(steps.size() == 2);
    if (steps.size() != 2) return;
    for (const auto& o : steps[1].objects) {
        std::printf(" [%s]", o.role.c_str());
        if (o.geometry) std::printf("(z %g..%g)", o.geometry->BoundingBox().m_min.z, o.geometry->BoundingBox().m_max.z);
    }
    std::printf("\n");
    CHECK(roles44(steps[1], "arrow") == 1 && roles44(steps[1], "removed") >= 1 && roles44(steps[1], "operated") == 0 &&
          roles44(steps[1], "previous") == 1);
    // The arrow points down from above (card 46C: it comes down onto the part taken off, its tip on that part's top at
    // z 18, its tail more than the part's height above it).
    for (const auto& o : steps[1].objects)
        if (o.role == "arrow")
            if (const auto* l = ON_LineCurve::Cast(o.geometry.get())) CHECK(l->PointAtStart().z > 18 + 12 && l->PointAtEnd().z >= 18 - 1e-3 && l->PointAtEnd().z < 19);
    dn::DiagramRequest rq;
    rq.steps = steps;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(c.ok());
    int redFill = 0, black = 0;
    for (const auto& it : sh.tiles[1].items) {
        if (it.role == "operated") ++redFill;
        if (it.role == "arrow" && it.fill && it.fillColor == dn::diagramStyle().color("ink")) ++black;
    }
    CHECK(redFill == 0 && black == 1);
    // The style can turn it off: the laid-open roof and wall are this step's again, no arrow.
    dn::DiagramStyle st = dn::diagramStyle();
    st.pressArrow = false;
    const auto off = dn::diagramStepsFromFrames({{"PRESS  压低南翼", "", &cps[1], &cps[2]}}, 1e-6, nullptr, &st);
    CHECK(off.size() == 1 && roles44(off[0], "arrow") == 0 && roles44(off[0], "operated") >= 1);
}

// ⑤ (dg_11): a dome (half an ellipsoid on a round hall, made with the app's boolean) drawn in the default axonometric:
// its side's light and dark greys meet along a smooth line, not a sawtooth along the triangles.
TEST(occt_diagram44g_dome_tone_line)
{
    dn::occt::installDirectEdit();
    const double tol = 0.001;
    auto ell = dn::ellipsoidSolid(ON_Plane(ON_3dPoint(0, 0, 8000), ON_3dVector::ZAxis), 20000, 20000, 12000, tol);
    auto cut = box44(-21000, -21000, -6000, 42000, 42000, 14000);
    CHECK(ell && cut);
    if (!ell || !cut) return;
    dn::BooleanResult r = dn::booleanSolids(*ell, *cut, dn::BooleanOp::Difference, tol);
    CHECK(r.error.empty() && r.breps.size() == 1);
    if (r.breps.size() != 1) return;
    // The round hall under it (40 m across, 8 m high).
    std::unique_ptr<ON_Brep> drum;
    {
        ON_Circle c(ON_Plane::World_xy, 20000);
        ON_Cylinder cy(c, 8000);
        drum.reset(ON_BrepCylinder(cy, true, true));
    }
    dn::DiagramRequest rq;
    dn::DiagramStep st;
    st.title = "DOME  穹顶";
    st.caption = "test";
    dn::DiagramObject a, b;
    a.geometry = std::shared_ptr<const ON_Geometry>(drum.release());
    b.geometry = std::shared_ptr<const ON_Geometry>(r.breps[0].release());
    st.objects = {a, b};
    rq.steps = {st};
    rq.metersPerUnit = 0.001;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    // The dome's light and dark pieces share a boundary on its side: their common points lie on one smooth line (a
    // straight fit in y), not a sawtooth a triangle wide.
    {
        const dn::DiagramStyle& sty = dn::diagramStyle();
        std::vector<ON_2dPoint> light, dark;
        for (const auto& it : sh.tiles[0].items) {
            if (it.source != 1 || !it.fill || it.kind != dn::DiagramItem::Kind::Polygon) continue;
            for (const auto& ring : it.rings)
                for (const auto& p : ring) {
                    if (it.fillColor == sty.color("side_light")) light.push_back(p);
                    if (it.fillColor == sty.color("side_dark")) dark.push_back(p);
                }
        }
        std::vector<ON_2dPoint> shared;
        for (const auto& p : light)
            for (const auto& q : dark)
                if (p.DistanceTo(q) < 1e-6) {
                    shared.push_back(p);
                    break;
                }
        double sy = 0, sx = 0, syy = 0, sxy = 0;
        for (const auto& p : shared) sy += p.y, sx += p.x, syy += p.y * p.y, sxy += p.x * p.y;
        const double n = double(shared.size()), det = n * syy - sy * sy;
        const double k = det != 0 ? (n * sxy - sx * sy) / det : 0, c = n > 0 ? (sx - k * sy) / n : 0;
        double off = 0;
        for (const auto& p : shared) off = std::max(off, std::abs(p.x - (c + k * p.y)));
        std::printf("  dome light / dark line: %zu shared points, %.2f drawing units at most off a straight line\n", shared.size(), off);
        CHECK(shared.size() >= 4);
        CHECK(off < 2.0);  // the plain average made a sawtooth 3 units out (2.98); weighted by angle 1.5
    }
    if (const char* out = std::getenv("DNURBS_44G_OUT")) {
        FILE* f = std::fopen(out, "w");
        if (f) {
            const std::string svg = dn::diagramSvg(sh);
            std::fwrite(svg.data(), 1, svg.size(), f);
            std::fclose(f);
        }
    }
}

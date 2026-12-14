// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clipping sections (docs/commands/clipping_sections.md, section 5).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"
#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Hatch.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct CSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    CSession()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setActiveViewport([] { return 1; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId box(const ON_3dPoint& lo, const ON_3dPoint& hi)
    {
        ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                           P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        return doc.add(*b);
    }
    dn::ObjectId sphere(const ON_3dPoint& c, double r)
    {
        std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(c, r)));
        return doc.add(*b);
    }
    // A clipping plane through `origin`, its normal `n` (the side cut away), on in all four viewports.
    dn::ObjectId plane(const ON_3dPoint& origin, const ON_3dVector& n, double half = 30)
    {
        ON_Plane p(origin, n);
        p.origin = origin - half * p.xaxis - half * p.yaxis;
        p.UpdateEquation();
        return doc.add(dn::makeClippingPlane(p, 0, 2 * half, 0, 2 * half, doc.viewportIds()));
    }
    const ON_ClippingPlaneSurface* clip(dn::ObjectId id) const { return dn::asClippingPlane(*doc.find(id)->geometry); }
    ON_Plane where(dn::ObjectId id) const
    {
        ON_Plane p = clip(id)->m_clipping_plane.m_plane;
        p.UpdateEquation();
        return p;
    }
};

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

double loopArea(const std::vector<ON_3dPoint>& l, const ON_Plane& p)
{
    double a = 0;
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        double x0, y0, x1, y1;
        p.ClosestPointTo(l[i], &x0, &y0);
        p.ClosestPointTo(l[i + 1], &x1, &y1);
        a += x0 * y1 - x1 * y0;
    }
    return std::abs(0.5 * a);
}

}  // namespace

// The cut of a mesh: chained into closed loops.
TEST(clipping_sections_mesh_loops)
{
    // A unit cube's six faces as quads, cut at z = 0.5: one square loop.
    std::vector<ON_3dPoint> v = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    std::vector<std::array<int, 4>> f = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    ON_Plane p(P(0, 0, 0.5), ON_3dVector::ZAxis);
    const auto loops = dn::meshSectionLoops(v, f, p, 1e-9);
    CHECK(loops.size() == 1);
    if (loops.empty()) return;
    CHECK(loops[0].front() == loops[0].back());
    CHECK(std::abs(loopArea(loops[0], p) - 1) < 1e-9);
}

// 1: a box and a sphere cut, sections on: the cut is capped (closed) with a thick outline.
TEST(clipping_sections_1_box_and_sphere_capped)
{
    CSession s;
    const dn::ObjectId box = s.box(P(0, 0, 0), P(10, 10, 10));
    const dn::ObjectId ball = s.sphere(P(25, 5, 5), 5);
    const dn::ObjectId plane = s.plane(P(15, 5, 5), ON_3dVector::ZAxis);  // cuts away what is above z = 5
    // Off at first.
    CHECK(!dn::sectionStyle(*s.clip(plane)).on);
    CHECK(dn::activeSections(s.doc, s.doc.viewportIds()[1]).empty());
    s.doc.setSelection({plane});
    s.type({"ClippingSections"});
    s.run.input(dn::Input::enter());
    const dn::SectionStyle st = dn::sectionStyle(*s.clip(plane));
    CHECK(st.on && st.fill == dn::SectionFill::Solid && st.color == ON_Color::UnsetColor);
    const auto active = dn::activeSections(s.doc, s.doc.viewportIds()[1]);
    CHECK(active.size() == 1);
    // The box: one square loop 10 x 10, capped; the ball: a circle of radius 5, capped.
    const auto cb = dn::cachedSection(s.doc.find(box)->geometry, s.where(plane));
    CHECK(cb && cb->loops.size() == 1 && cb->caps.size() == 1);
    if (cb && !cb->loops.empty()) CHECK(std::abs(loopArea(cb->loops[0], s.where(plane)) - 100) < 0.5);
    const auto cs = dn::cachedSection(s.doc.find(ball)->geometry, s.where(plane));
    CHECK(cs && cs->loops.size() == 1 && cs->caps.size() == 1);
    if (cs && !cs->caps.empty()) {
        const auto* h = ON_Hatch::Cast(cs->caps[0].get());
        CHECK(h && std::abs(dn::hatchArea(*h) - ON_PI * 25) < 0.02 * ON_PI * 25);
    }
    // An open surface cut: the outline only.
    std::unique_ptr<ON_Brep> open(ON_BrepBox(std::array<ON_3dPoint, 8>{P(40, 0, 0), P(50, 0, 0), P(50, 10, 0), P(40, 10, 0), P(40, 0, 10),
                                                                     P(50, 0, 10), P(50, 10, 10), P(40, 10, 10)}.data()));
    open->DeleteFace(open->m_F[0], true);
    open->Compact();
    CHECK(!open->IsSolid());
    const dn::ObjectId openId = s.doc.add(*open);
    const auto co = dn::cachedSection(s.doc.find(openId)->geometry, s.where(plane));
    CHECK(co && !co->loops.empty() && co->caps.empty());
    // Not cut: nothing.
    CHECK(!dn::cachedSection(s.doc.find(box)->geometry, ON_Plane(P(0, 0, 50), ON_3dVector::ZAxis)));
    // One undo step turns it off again.
    s.type({"Undo"});
    CHECK(!dn::sectionStyle(*s.clip(plane)).on);
}

// 2 and 7: the cut is worked out when the object or plane changes only; asked again (a new frame, the view turned) it
// is handed back as it is. Moving the plane (dragging it) gives the cut there.
TEST(clipping_sections_2_7_cached_and_live)
{
    CSession s;
    const dn::ObjectId box = s.box(P(0, 0, 0), P(10, 10, 10));
    const dn::ObjectId plane = s.plane(P(5, 5, 5), ON_3dVector::ZAxis);
    const auto g = s.doc.find(box)->geometry;
    const auto first = dn::cachedSection(g, s.where(plane));
    const long made = dn::sectionCutsMade();
    for (int frame = 0; frame < 50; ++frame) CHECK(dn::cachedSection(g, s.where(plane)) == first);
    CHECK(dn::sectionCutsMade() == made);
    // The plane dragged up: the section where it is now.
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 3);
    const auto moved = dn::activeSections(s.doc, s.doc.viewportIds()[1], {plane}, up);
    CHECK(moved.empty());  // sections are off on it
    s.doc.replace(plane, *dn::withSectionStyle(*s.clip(plane), [] {
        dn::SectionStyle st;
        st.on = true;
        return st;
    }()));
    const auto moved2 = dn::activeSections(s.doc, s.doc.viewportIds()[1], {plane}, up);
    CHECK(moved2.size() == 1);
    if (moved2.empty()) return;
    CHECK(std::abs(moved2[0].where.origin.z - 8) < 1e-9);
    const auto at8 = dn::cachedSection(g, moved2[0].where);
    CHECK(at8 && !at8->loops.empty() && std::abs(at8->loops[0][0].z - 8) < 1e-9);
    CHECK(dn::sectionCutsMade() == made + 1);
    // The object changed (replaced): worked out again.
    s.doc.replace(box, *ON_Brep::Cast(g.get()));
    const auto again = dn::cachedSection(s.doc.find(box)->geometry, s.where(plane));
    CHECK(again && again != first);
}

// 3: Fill=Hatch: the style says so and keeps its pattern; it reads back from the plane.
TEST(clipping_sections_3_hatch)
{
    CSession s;
    s.box(P(0, 0, 0), P(10, 10, 10));
    const dn::ObjectId plane = s.plane(P(5, 5, 5), ON_3dVector::ZAxis);
    s.type({"ClippingSections", "Fill"});  // Solid -> Hatch
    s.type({"Pattern", "Hatch2", "LineWidth", "4"});
    s.doc.setSelection({plane});
    s.run.input(dn::Input::enter());
    const dn::SectionStyle st = dn::sectionStyle(*s.clip(plane));
    CHECK(st.on && st.fill == dn::SectionFill::Hatch);
    CHECK(st.pattern == 2);
    CHECK(st.lineWidth == 4);
    CHECK(dn::sectionStyleFromText(dn::sectionStyleText(st)) == st);
    // Put back as it starts (the options are remembered).
    s.doc.setSelection({plane});
    s.type({"ClippingSections", "Pattern", "1", "LineWidth", "3", "Solid"});
    s.run.input(dn::Input::enter());
    s.type({"ClippingSections"});
    CHECK(s.run.prompt().options[0].value == "Solid");
    s.run.input(dn::Input::escape());
    // ClearClippingSections turns it off.
    s.doc.setSelection({plane});
    s.type({"ClearClippingSections"});
    CHECK(!dn::sectionStyle(*s.clip(plane)).on);
}

// 4: ExtractClippingSections: closed curves (and a hatch) where the plane cuts, lying in it.
TEST(clipping_sections_4_extract)
{
    CSession s;
    s.box(P(0, 0, 0), P(10, 10, 10));
    s.sphere(P(25, 5, 5), 5);
    const dn::ObjectId plane = s.plane(P(15, 5, 4), ON_3dVector::ZAxis);
    const size_t before = s.doc.objects().size();
    s.doc.setSelection({plane});
    s.type({"ExtractClippingSections"});
    int curves = 0, hatches = 0;
    for (const dn::Object& o : s.doc.objects()) {
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
            ++curves;
            CHECK(c->IsClosed());
            ON_BoundingBox b = c->BoundingBox();
            CHECK(std::abs(b.m_min.z - 4) < 1e-6 && std::abs(b.m_max.z - 4) < 1e-6);
        }
        if (ON_Hatch::Cast(o.geometry.get())) ++hatches;
    }
    CHECK(curves == 2);
    CHECK(hatches == 2);
    CHECK(s.doc.objects().size() == before + 4);
    CHECK(s.doc.selected().size() == 4);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == before);
}

// 5: ExtractClippingSlices, spacing 5, 10 of them: 10 sets of curves 5 apart.
TEST(clipping_sections_5_slices)
{
    CSession s;
    s.box(P(0, 0, 0), P(10, 10, 60));
    const dn::ObjectId plane = s.plane(P(5, 5, 52), ON_3dVector::ZAxis);
    s.doc.setSelection({plane});
    s.type({"ExtractClippingSlices"});
    // Pre-selected: straight to the options; Enter makes them.
    s.type({"Spacing", "5", "Count", "10"});
    s.run.input(dn::Input::enter());
    std::vector<double> heights;
    for (const dn::Object& o : s.doc.objects())
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) heights.push_back(c->PointAtStart().z);
    std::sort(heights.begin(), heights.end());
    CHECK(heights.size() == 10);
    for (size_t i = 0; i < heights.size(); ++i) CHECK(std::abs(heights[i] - (7 + 5.0 * double(i))) < 1e-6);
}

// 6: saved and opened: the style comes back (from the plane's Rhino 8 section style too).
TEST(clipping_sections_6_file)
{
    const std::string path = tempPath("dnurbs_clipping_sections.3dm");
    {
        CSession s;
        s.box(P(0, 0, 0), P(10, 10, 10));
        const dn::ObjectId plane = s.plane(P(5, 5, 5), ON_3dVector::ZAxis);
        dn::SectionStyle st;
        st.on = true;
        st.fill = dn::SectionFill::Hatch;
        st.pattern = 3;
        st.lineWidth = 5;
        st.color = ON_Color(200, 40, 40);
        s.doc.replace(plane, *dn::withSectionStyle(*s.clip(plane), st));
        std::string err;
        CHECK(dn::write3dm(s.doc, path, &err));
    }
    {
        dn::Document doc;
        std::string err;
        CHECK(dn::read3dm(doc, path, &err));
        int found = 0;
        for (const dn::Object& o : doc.objects())
            if (o.geometry && dn::isClippingPlane(*o.geometry)) {
                ++found;
                const dn::SectionStyle st = dn::sectionStyle(*o.geometry);
                CHECK(st.on && st.fill == dn::SectionFill::Hatch && st.pattern == 3 && st.lineWidth == 5);
                CHECK(st.color == ON_Color(200, 40, 40));
            }
        CHECK(found == 1);
    }
    // As Rhino keeps it: the attributes' section style alone gives the same.
    {
        dn::SectionStyle st;
        st.on = true;
        st.fill = dn::SectionFill::Solid;
        st.color = ON_Color(10, 120, 30);
        st.lineWidth = 2;
        ON_Plane p(P(0, 0, 0), ON_3dVector::ZAxis);
        const ON_ClippingPlaneSurface bare = dn::makeClippingPlane(p, 0, 1, 0, 1, {});
        const auto styled = dn::withSectionStyle(bare, st);
        ON_3dmObjectAttributes attrs;
        dn::sectionStyleToAttributes(*styled, attrs);
        ON_SectionStyle ss;
        CHECK(attrs.SectionAttributesSource() == ON::SectionAttributesSource::FromObject);
        CHECK(attrs.CustomSectionStyle(&ss) != nullptr);
        CHECK(ss.BackgroundFillMode() == ON_SectionStyle::SectionBackgroundFillMode::SolidColor);
        CHECK(ss.BoundaryWidthScale() == 2);
        const auto back = dn::sectionStyleFromAttributes(bare, attrs);
        CHECK(back != nullptr);
        if (back) CHECK(dn::sectionStyle(*back) == st);
    }
    std::remove(path.c_str());
}

// SaveClippingSectionViews, SaveClippingSectionCPlanes, ViewClippingSections.
TEST(clipping_sections_views_and_cplanes)
{
    CSession s;
    s.box(P(0, 0, 0), P(10, 10, 10));
    const dn::ObjectId a = s.plane(P(5, 5, 5), ON_3dVector::ZAxis);
    const dn::ObjectId b = s.plane(P(5, 5, 5), ON_3dVector::XAxis);
    s.doc.setObjectName(a, "Plan cut");
    s.doc.setSelection({a, b});
    s.type({"SaveClippingSectionViews"});
    CHECK(s.doc.namedViews().size() == 2);
    if (s.doc.namedViews().size() == 2) {
        CHECK(s.doc.namedViews()[0].name == "Plan cut");
        const ON_Viewport& vp = s.doc.namedViews()[0].view.m_vp;
        CHECK(vp.IsParallelProjection());
        CHECK(vp.CameraDirection().UnitVector() * ON_3dVector::ZAxis < -0.999);  // looking down at the section
    }
    s.doc.setSelection({a, b});
    s.type({"SaveClippingSectionCPlanes"});
    CHECK(s.doc.namedCPlanes().size() == 2);
    if (!s.doc.namedCPlanes().empty()) CHECK(s.doc.namedCPlanes()[0].second.zaxis * ON_3dVector::ZAxis > 0.999);
    // ViewClippingSections turns the viewport (through the window's hook).
    std::optional<ON_3dmView> shown;
    s.run.setNamedViewHooks(nullptr, [&](const ON_3dmView& v, bool) {
        shown = v;
        return true;
    });
    s.doc.setSelection({b});
    s.type({"ViewClippingSections"});
    CHECK(shown.has_value());
    if (shown) CHECK(shown->m_vp.CameraDirection().UnitVector() * ON_3dVector::XAxis < -0.999);
}

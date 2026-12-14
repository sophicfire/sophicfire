// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pipe (docs/commands/pipe.md).
#include <cmath>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    void select(const ON_Geometry& g) { doc.setSelection({doc.add(g)}); }
    // The pipes made (breps), in order.
    std::vector<const ON_Brep*> pipes() const
    {
        std::vector<const ON_Brep*> v;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) v.push_back(b);
        return v;
    }
    const ON_Brep* pipe() const
    {
        const auto v = pipes();
        return v.size() == 1 ? v[0] : nullptr;
    }
};
bool near(double a, double b, double rel = 0.01) { return std::abs(a - b) <= rel * std::abs(b); }
bool solidWithVolume(const ON_Brep* b, double v)
{
    return b && b->IsValid() && b->IsSolid() && near(dn::meshVolume(*b), v);
}
}  // namespace

TEST(pipe_1_flat)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "Flat", "1", "", ""});
    CHECK(!s.run.active() && solidWithVolume(s.pipe(), 10 * ON_PI));
    CHECK(s.doc.objects().size() == 2);  // the path stays
}

TEST(pipe_2_round)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "Round", "1", "", ""});
    const ON_Brep* b = s.pipe();
    CHECK(solidWithVolume(b, 10 * ON_PI + 4 * ON_PI / 3));
    if (b) {
        const ON_BoundingBox bb = b->BoundingBox();
        CHECK(std::abs(bb.m_min.x + 1) < 1e-3 && std::abs(bb.m_max.x - 11) < 1e-3);
    }
}

TEST(pipe_3_open)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "None", "1", "", ""});
    const ON_Brep* b = s.pipe();
    int open = 0;
    if (b)
        for (int i = 0; i < b->m_E.Count(); ++i) open += b->m_E[i].m_ti.Count() == 1;
    CHECK(b && b->IsValid() && !b->IsSolid() && open == 2);
}

TEST(pipe_4_tapered)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "1", "2", ""});
    const ON_Brep* b = s.pipe();
    CHECK(solidWithVolume(b, ON_PI * 10 / 3 * (1 + 2 + 4)));  // a frustum
    if (b) {
        ON_BoundingBox bb;
        b->GetTightBoundingBox(bb);
        CHECK(std::abs(bb.m_max.y - 2) < 1e-3);
    }
}

TEST(pipe_5_radius_between)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "1", "", "5,0", "3", ""});
    const ON_Brep* b = s.pipe();
    // Two frustums: 1 to 3 over 5, then 3 to 1.
    CHECK(solidWithVolume(b, 2 * ON_PI * 5 / 3 * (1 + 3 + 9)));
    if (b) {
        ON_BoundingBox bb;
        b->GetTightBoundingBox(bb);
        CHECK(std::abs(bb.m_max.y - 3) < 1e-3);
    }
}

TEST(pipe_6_ring)
{
    Session s;
    s.select(ON_ArcCurve(ON_Circle(ON_xy_plane, 2)));
    s.type({"Pipe", "0.5", ""});  // no end radius for a ring; Enter: no radii between
    CHECK(!s.run.active() && solidWithVolume(s.pipe(), 2 * ON_PI * 2 * ON_PI * 0.25));
}

TEST(pipe_7_corner)
{
    Session s;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10)}) pl.Append(p);
    s.select(ON_PolylineCurve(pl));
    s.type({"Pipe", "1", "", ""});
    CHECK(solidWithVolume(s.pipe(), 20 * ON_PI));  // a mitre keeps the volume of length times section
}

TEST(pipe_8_freeform)
{
    Session s;
    ON_3dPoint pts[] = {P(0, 0), P(5, 4), P(10, -2), P(16, 3, 2)};
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, 4, 4, pts);
    s.select(c);
    s.type({"Pipe", "1", "", ""});
    const ON_Brep* b = s.pipe();
    const double len = dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
    CHECK(solidWithVolume(b, ON_PI * len));
    // Sections are round: points of the surface stay 1 from the path.
    bool round = b != nullptr;
    if (b) {
        const ON_Surface* srf = nullptr;
        for (int i = 0; i < b->m_F.Count() && !srf; ++i)
            if (!b->m_F[i].SurfaceOf()->IsPlanar()) srf = b->m_F[i].SurfaceOf();
        for (int i = 1; round && srf && i < 10; ++i)
            for (int j = 0; round && j < 8; ++j) {
                const ON_3dPoint q = srf->PointAt(srf->Domain(0).ParameterAt(j / 8.0), srf->Domain(1).ParameterAt(i / 10.0));
                const double t = dn::closestParameter(c, q);
                round = std::abs(c.PointAt(t).DistanceTo(q) - 1) < 0.02;
            }
    }
    CHECK(round);
}

TEST(pipe_9_two_paths)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 10), P(10, 10)));
    s.doc.setSelection({a, b});
    s.type({"Pipe", "1", ""});  // two paths: no radii between, made after the end radius
    CHECK(!s.run.active() && s.pipes().size() == 2);
}

TEST(pipe_10_rejects_cancel_undo)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "0"});
    CHECK(s.run.active() && s.said.find("more than zero") != std::string::npos);
    s.type({"Thick"});
    CHECK(s.run.active() && s.said.find("not available") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.pipes().empty());
    s.type({"SelAll", "Pipe", "1", "", ""});
    CHECK(s.pipes().size() == 1);
    s.type({"Undo"});
    CHECK(s.pipes().empty());
}

TEST(pipe_11_groove)
{
    Session s;
    s.select(ON_LineCurve(P(-2, 0, 5), P(22, 0, 5)));
    s.type({"Pipe", "1", "", ""});
    ON_Polyline pl;
    for (const auto& p : {P(0, -5), P(20, -5), P(20, 5), P(0, 5), P(0, -5)}) pl.Append(p);
    std::string why;
    auto box = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 5), true, kTol, why);
    const ON_Brep* pipe = s.pipe();
    CHECK(pipe != nullptr);
    if (pipe) {
        const auto r = dn::booleanSolids(*box, *pipe, dn::BooleanOp::Difference, kTol);
        CHECK(r.error.empty() && r.breps.size() == 1 && solidWithVolume(r.breps[0].get(), 1000 - ON_PI / 2 * 20));
    }
}

TEST(pipe_12_file)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Pipe", "Round", "1", "", ""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_pipe.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Brep* b = nullptr;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) b = x;
    CHECK(solidWithVolume(b, 10 * ON_PI + 4 * ON_PI / 3));
    std::filesystem::remove(path);
}

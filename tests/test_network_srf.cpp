// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// NetworkSrf (docs/commands/network_srf.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId add(const ON_Curve& c) { return doc.add(c); }
    dn::ObjectId through(std::initializer_list<ON_3dPoint> pts)
    {
        auto c = dn::curveThrough(std::vector<ON_3dPoint>(pts), false);
        return add(*c);
    }
    const ON_Brep* network(const std::vector<dn::ObjectId>& ids)
    {
        doc.setSelection(ids);
        run.typed("NetworkSrf");
        if (run.active()) run.typed("");
        const auto sel = doc.selected();
        return sel.size() == 1 ? ON_Brep::Cast(doc.find(sel[0])->geometry.get()) : nullptr;
    }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
};

// How far the curve lies from the surface at most.
double away(const ON_Curve& c, const ON_Brep& b)
{
    double worst = 0;
    for (int k = 0; k <= 60; ++k) {
        double u, v;
        worst = std::max(worst, dn::nearestOnSurface(*b.m_F[0].SurfaceOf(), c.PointAt(c.Domain().ParameterAt(k / 60.0)), u, v));
    }
    return worst;
}

double reported(const std::string& said)
{
    const size_t at = said.rfind("within ");
    return at == std::string::npos ? -1 : std::atof(said.c_str() + at + 7);
}

// The 3 x 3 network: a 10 x 10 square's sides and a crossing arch each way, up to z = 3 in the middle.
std::vector<dn::ObjectId> arches(Session& s, bool shuffled = false)
{
    std::vector<dn::ObjectId> ids;
    ids.push_back(s.add(ON_LineCurve(P(0, 0), P(10, 0))));
    ids.push_back(s.add(ON_LineCurve(shuffled ? P(10, 10) : P(0, 10), shuffled ? P(0, 10) : P(10, 10))));
    ids.push_back(shuffled ? s.through({P(10, 5), P(5, 5, 3), P(0, 5)}) : s.through({P(0, 5), P(5, 5, 3), P(10, 5)}));
    ids.push_back(s.add(ON_LineCurve(P(0, 0), P(0, 10))));
    ids.push_back(s.add(ON_LineCurve(shuffled ? P(10, 10) : P(10, 0), shuffled ? P(10, 0) : P(10, 10))));
    ids.push_back(s.through({P(5, 0), P(5, 5, 3), P(5, 10)}));
    if (shuffled) std::reverse(ids.begin(), ids.end());
    return ids;
}
}  // namespace

TEST(networksrf_1_square_is_flat)
{
    Session s;
    const auto b = s.network({s.add(ON_LineCurve(P(0, 0), P(10, 0))), s.add(ON_LineCurve(P(0, 10), P(10, 10))),
                              s.add(ON_LineCurve(P(0, 0), P(0, 10))), s.add(ON_LineCurve(P(10, 0), P(10, 10)))});
    CHECK(b && b->IsValid());
    ON_Plane pl;
    CHECK(b && b->m_F[0].IsPlanar(&pl, 1e-6) && std::abs(pl.origin.z) < 1e-6);
    if (b) {
        const ON_Surface* srf = b->m_F[0].SurfaceOf();
        ON_BoundingBox bb = srf->BoundingBox();
        CHECK(bb.m_min.DistanceTo(P(0, 0)) < 1e-6 && bb.m_max.DistanceTo(P(10, 10)) < 1e-6);
    }
}

TEST(networksrf_2_arches)
{
    Session s;
    const auto ids = arches(s);
    const auto b = s.network(ids);
    CHECK(b && b->IsValid());
    double worst = 0;
    if (b)
        for (auto id : ids) worst = std::max(worst, away(*s.curve(id), *b));
    CHECK(worst < s.doc.absoluteTolerance());
    const double dev = reported(s.said);
    CHECK(dev >= 0 && dev < s.doc.absoluteTolerance() && std::abs(dev - worst) < 0.0005);
    double u, v;
    CHECK(b && dn::nearestOnSurface(*b->m_F[0].SurfaceOf(), P(5, 5, 3), u, v) < 1e-3);
}

TEST(networksrf_3_wavy_4_by_3)
{
    Session s;
    auto f = [](double x, double y) { return 2 * std::sin(x / 3) * std::cos(y / 4); };
    std::vector<dn::ObjectId> ids;
    for (double y : {0.0, 4.0, 8.0}) {
        std::vector<ON_3dPoint> pts;
        for (int k = 0; k <= 24; ++k) pts.push_back(P(k * 0.5, y, f(k * 0.5, y)));
        ids.push_back(s.add(*dn::curveThrough(pts, false)));
    }
    for (double x : {0.0, 4.0, 8.0, 12.0}) {
        std::vector<ON_3dPoint> pts;
        for (int k = 0; k <= 16; ++k) pts.push_back(P(x, k * 0.5, f(x, k * 0.5)));
        ids.push_back(s.add(*dn::curveThrough(pts, false)));
    }
    const auto b = s.network(ids);
    CHECK(b && b->IsValid());
    double worst = 0;
    if (b)
        for (auto id : ids) worst = std::max(worst, away(*s.curve(id), *b));
    CHECK(worst < s.doc.absoluteTolerance());
    CHECK(std::abs(reported(s.said) - worst) < 0.0005);
}

TEST(networksrf_4_order_and_direction_do_not_matter)
{
    Session a, b;
    const auto sa = a.network(arches(a));
    const auto sb = b.network(arches(b, true));
    CHECK(sa && sb);
    double worst = 0;
    if (sa && sb) {
        const ON_Surface* x = sa->m_F[0].SurfaceOf();
        for (int i = 0; i <= 10; ++i)
            for (int j = 0; j <= 10; ++j) {
                double u, v;
                worst = std::max(worst, dn::nearestOnSurface(*sb->m_F[0].SurfaceOf(),
                                                             x->PointAt(x->Domain(0).ParameterAt(i / 10.0), x->Domain(1).ParameterAt(j / 10.0)), u, v));
            }
    }
    CHECK(worst < a.doc.absoluteTolerance());
}

TEST(networksrf_5_small_gaps)
{
    Session s;
    auto ids = arches(s);
    // Lift the middle arch of the second direction by 0.005 (5 x the tolerance): it misses the others a little.
    const auto mid = ids[5];
    std::unique_ptr<ON_Curve> lifted(s.curve(mid)->DuplicateCurve());
    lifted->Translate(ON_3dVector(0, 0, 0.005));
    s.doc.remove(mid);
    ids[5] = s.add(*lifted);
    const auto b = s.network(ids);
    CHECK(b && b->IsValid());
    double u, v;
    // Through the middle of the gap at the centre crossing.
    CHECK(b && dn::nearestOnSurface(*b->m_F[0].SurfaceOf(), P(5, 5, 3.0025), u, v) < 1e-3);
}

TEST(networksrf_6_a_curve_misses)
{
    Session s;
    auto ids = arches(s);
    // The middle arch of the first direction stops short of the right side.
    s.doc.remove(ids[2]);
    ids[2] = s.through({P(0, 5), P(4, 5, 2.9), P(8, 5, 1)});
    const auto b = s.network(ids);
    CHECK(!b && s.said.find("do not cross") != std::string::npos);
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2 && std::find(sel.begin(), sel.end(), ids[2]) != sel.end());
    CHECK(s.doc.objects().size() == 6);
}

TEST(networksrf_7_undo_and_file)
{
    Session s;
    const auto b = s.network(arches(s));
    CHECK(b);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 6);
    s.run.typed("Redo");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_networksrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) valid += x->IsValid();
    CHECK(valid == 1);
    std::filesystem::remove(path);
}

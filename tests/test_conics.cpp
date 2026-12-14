// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Parabola, Parabola3Pt, Hyperbola, Conic (docs/commands/conics.md, section 5).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Conics.h"
#include "core/CurveMath.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

const ON_NurbsCurve* curveAt(const dn::Document& doc, size_t i)
{
    return i < doc.objects().size() ? ON_NurbsCurve::Cast(doc.objects()[i].geometry.get()) : nullptr;
}

std::vector<ON_3dPoint> samples(const ON_Curve& c, int n = 200)
{
    std::vector<ON_3dPoint> out;
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / n)));
    return out;
}

double distanceTo(const ON_Curve& c, const ON_3dPoint& p)
{
    return c.PointAt(dn::closestParameter(c, p)).DistanceTo(p);
}

// The conic through five points of the curve, as x^2 + B xy + C y^2 + D x + E y + F = 0; returns B^2 - 4C
// (below zero an ellipse, zero a parabola, above zero a hyperbola).
double discriminant(const ON_Curve& c)
{
    double m[5][6];
    for (int r = 0; r < 5; ++r) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(0.1 + 0.2 * r));
        const double row[6] = {p.x * p.y, p.y * p.y, p.x, p.y, 1, -p.x * p.x};
        for (int k = 0; k < 6; ++k) m[r][k] = row[k];
    }
    for (int col = 0; col < 5; ++col) {
        int best = col;
        for (int r = col + 1; r < 5; ++r)
            if (std::abs(m[r][col]) > std::abs(m[best][col])) best = r;
        for (int k = 0; k < 6; ++k) std::swap(m[col][k], m[best][k]);
        for (int r = 0; r < 5; ++r) {
            if (r == col) continue;
            const double f = m[r][col] / m[col][col];
            for (int k = 0; k < 6; ++k) m[r][k] -= f * m[col][k];
        }
    }
    const double B = m[0][5] / m[0][0], C = m[1][5] / m[1][1];
    return B * B - 4 * C;
}

}  // namespace

TEST(conics_1_parabola_focus_directrix)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Parabola");
    run.input(dn::Input::picked(P(0, 1)));   // focus
    run.input(dn::Input::picked(P(0, 5)));   // opens up
    run.input(dn::Input::picked(P(4, 4)));   // end: x = 4 (with the focus at (0,1), y = x^2 / 4)
    CHECK(doc.objects().size() == 1);
    const auto* c = curveAt(doc, 0);
    CHECK(c && c->Degree() == 2 && c->CVCount() == 3);
    if (!c) return;
    double worst = 0;
    for (const auto& p : samples(*c)) worst = std::max(worst, std::abs(p.DistanceTo(P(0, 1)) - (p.y + 1)));
    CHECK(worst < 1e-9);
    CHECK(c->PointAtStart().DistanceTo(P(-4, 4)) < 1e-12 && c->PointAtEnd().DistanceTo(P(4, 4)) < 1e-12);

    // From the vertex, one side, focus marked: the same parabola from x = 0 to 4 and a point at the focus.
    dn::Document doc2;
    dn::CommandRunner run2(doc2);
    run2.typed("Parabola");
    run2.input(dn::Input::typed("Vertex"));
    run2.input(dn::Input::typed("OneSide"));
    run2.input(dn::Input::typed("MarkFocus"));
    run2.input(dn::Input::picked(P(0, 0)));
    run2.input(dn::Input::picked(P(0, 1)));
    run2.input(dn::Input::picked(P(4, 4)));
    CHECK(doc2.objects().size() == 2);
    const auto* c2 = curveAt(doc2, 0);
    const auto* f = doc2.objects().size() == 2 ? ON_Point::Cast(doc2.objects()[1].geometry.get()) : nullptr;
    CHECK(c2 && c2->PointAtStart().DistanceTo(P(0, 0)) < 1e-12 && c2->PointAtEnd().DistanceTo(P(4, 4)) < 1e-12);
    CHECK(f && f->point.DistanceTo(P(0, 1)) < 1e-12);
    if (c2) {
        double w2 = 0;
        for (const auto& p : samples(*c2)) w2 = std::max(w2, std::abs(p.DistanceTo(P(0, 1)) - (p.y + 1)));
        CHECK(w2 < 1e-9);
    }
    // The options are remembered after a finished run.
    run2.typed("Parabola");
    CHECK(run2.promptLine().find("Vertex of parabola") != std::string::npos);
    CHECK(run2.promptLine().find("OneSide=Yes") != std::string::npos && run2.promptLine().find("MarkFocus=Yes") != std::string::npos);
    run2.input(dn::Input::typed("OneSide"));
    run2.input(dn::Input::typed("MarkFocus"));
    run2.input(dn::Input::typed("Focus"));
    run2.input(dn::Input::picked(P(0, 1)));
    run2.input(dn::Input::picked(P(0, 2)));
    run2.input(dn::Input::picked(P(4, 4)));
    CHECK(doc2.objects().size() == 3);
}

TEST(conics_2_parabola_3pt)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Parabola3Pt");
    run.input(dn::Input::picked(P(-4, 0)));
    run.input(dn::Input::picked(P(0, 4)));
    run.input(dn::Input::picked(P(4, 0)));
    const auto* c = curveAt(doc, 0);
    CHECK(c && c->Degree() == 2);
    if (!c) return;
    CHECK(distanceTo(*c, P(-4, 0)) < 1e-9 && distanceTo(*c, P(0, 4)) < 1e-9 && distanceTo(*c, P(4, 0)) < 1e-9);
    // The vertex: the highest point, with a level tangent.
    const double mid = c->Domain().Mid();
    CHECK(c->PointAt(mid).DistanceTo(P(0, 4)) < 1e-12);
    CHECK(std::abs(c->TangentAt(mid).y) < 1e-12);
    for (const auto& p : samples(*c)) CHECK(p.y <= 4 + 1e-12);
    // Not symmetric: (0,0), (1,3), (4,0): y = x (4 - x), vertex (2,4).
    run.typed("Parabola3Pt");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(1, 3)));
    run.input(dn::Input::picked(P(4, 0)));
    const auto* c2 = curveAt(doc, 1);
    CHECK(c2 && distanceTo(*c2, P(1, 3)) < 1e-9 && c2->PointAt(c2->Domain().Mid()).DistanceTo(P(2, 4)) < 1e-12);
}

TEST(conics_3_hyperbola)
{
    auto check = [](const ON_Curve& c, const ON_3dPoint& f1, const ON_3dPoint& f2, double twoA) {
        double worst = 0;
        for (const auto& p : samples(c)) worst = std::max(worst, std::abs(std::abs(p.DistanceTo(f1) - p.DistanceTo(f2)) - twoA));
        return worst;
    };
    // Centre, focus at c = 5, vertex at a = 3 (so b = 4), half length 6.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.typed("Hyperbola");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 0)));
    run.input(dn::Input::picked(P(3, 1)));  // only its place along the axis counts
    run.input(dn::Input::picked(P(9, 6)));
    CHECK(said.find("Hyperbola: a 3") != std::string::npos && said.find("b 4") != std::string::npos);
    const auto* c = curveAt(doc, 0);
    CHECK(c && c->Degree() == 2 && c->IsRational());
    if (c) {
        CHECK(check(*c, P(5, 0), P(-5, 0), 6) < 1e-9);
        CHECK(std::abs(std::abs(c->PointAtStart().y) - 6) < 1e-12 && c->PointAt(c->Domain().Mid()).DistanceTo(P(3, 0)) < 1e-12);
    }
    // FromCoefficients a = 3, b = 4, axis along y, both sides, half length typed.
    dn::Document doc2;
    dn::CommandRunner run2(doc2);
    run2.typed("Hyperbola");
    run2.input(dn::Input::typed("FromCoefficients"));
    run2.input(dn::Input::typed("BothSides"));
    run2.input(dn::Input::picked(P(0, 0)));
    run2.input(dn::Input::typed("3"));
    run2.input(dn::Input::typed("4"));
    run2.input(dn::Input::picked(P(0, 10)));
    run2.input(dn::Input::typed("8"));
    CHECK(doc2.objects().size() == 2);
    for (size_t i = 0; i < 2; ++i) {
        const auto* b = curveAt(doc2, i);
        CHECK(b && check(*b, P(0, 5), P(0, -5), 6) < 1e-9);
    }
    // a typed at the vertex prompt must be less than c.
    said.clear();
    run.typed("Hyperbola");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 0)));
    run.input(dn::Input::typed("6"));
    CHECK(said.find("less than the distance to the focus") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(conics_4_conic_rho)
{
    const ON_3dPoint a = P(0, 0), t = P(2, 4), e = P(4, 0);
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    auto make = [&](const std::string& rho) {
        run.typed("Conic");
        run.input(dn::Input::picked(a));
        run.input(dn::Input::picked(t));
        run.input(dn::Input::picked(e));
        run.input(dn::Input::typed(rho));
    };
    make("0.5");
    make("0.3");
    make("0.7");
    CHECK(doc.objects().size() == 3);
    // rho 0.5: the parabola through these ends with these tangents (the quadratic with the same three points).
    const auto* half = curveAt(doc, 0);
    double x0 = 0, x1 = 0;
    const auto para = dn::parabolaThrough(a, P(2, 2), e, x0, x1, 1e-9);  // its middle point is (a + 2t + e) / 4
    const auto pc = para ? dn::parabolaCurve(*para, x0, x1) : nullptr;
    CHECK(half && pc);
    if (half && pc) {
        double worst = 0;
        for (int i = 0; i <= 100; ++i) {
            const double s = i / 100.0;
            worst = std::max(worst, half->PointAt(half->Domain().ParameterAt(s)).DistanceTo(pc->PointAt(pc->Domain().ParameterAt(s))));
        }
        CHECK(worst < 1e-12);
        CHECK(std::abs(discriminant(*half)) < 1e-9);
    }
    const auto* ell = curveAt(doc, 1);
    const auto* hyp = curveAt(doc, 2);
    CHECK(ell && discriminant(*ell) < -1e-3);
    CHECK(hyp && discriminant(*hyp) > 1e-3);
    CHECK(said.find("rho 0.3 (ellipse arc)") != std::string::npos && said.find("rho 0.7 (hyperbola)") != std::string::npos);
    // rho from a point the conic passes through.
    if (ell) {
        const ON_3dPoint through = ell->PointAt(ell->Domain().ParameterAt(0.3));
        run.typed("Conic");
        run.input(dn::Input::picked(a));
        run.input(dn::Input::picked(t));
        run.input(dn::Input::picked(e));
        run.input(dn::Input::picked(through));
        CHECK(said.find("Conic: rho 0.3 (ellipse arc).", said.find("rho 0.7")) != std::string::npos);
        const auto* c = curveAt(doc, 3);
        CHECK(c && distanceTo(*c, through) < 1e-9);
    }
    // Out of range.
    said.clear();
    run.typed("Conic");
    run.input(dn::Input::picked(a));
    run.input(dn::Input::picked(t));
    run.input(dn::Input::picked(e));
    run.input(dn::Input::typed("1"));
    CHECK(said.find("Rho must be more than 0 and less than 1.") != std::string::npos);
    run.input(dn::Input::picked(P(10, 10)));
    CHECK(said.find("pick a point inside the triangle") != std::string::npos);
    // Enter takes the last rho used (0.3, from the finished run before).
    run.input(dn::Input::enter());
    CHECK(said.find("rho 0.3") != std::string::npos);
}

TEST(conics_5_undo_escape)
{
    // Card 75D: what is remembered is set here, not left by tests 2 and 3 (run alone, BothSides was still No): a
    // finished Hyperbola with BothSides=Yes, in a document of its own,
    {
        dn::Document setup;
        dn::CommandRunner first(setup);
        first.typed("Hyperbola");
        first.input(dn::Input::typed("BothSides=Yes"));
        first.input(dn::Input::picked(P(0, 0)));
        first.input(dn::Input::picked(P(5, 0)));
        first.input(dn::Input::picked(P(3, 1)));
        first.input(dn::Input::picked(P(9, 6)));
        CHECK(setup.objects().size() == 2);
        // and a finished Parabola from its focus, one side off, no focus mark.
        first.typed("Parabola");
        first.input(dn::Input::typed("Focus"));
        first.input(dn::Input::typed("OneSide=No"));
        first.input(dn::Input::typed("MarkFocus=No"));
        first.input(dn::Input::picked(P(0, 1)));
        first.input(dn::Input::picked(P(0, 5)));
        first.input(dn::Input::picked(P(4, 4)));
        CHECK(setup.objects().size() == 3);
    }
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Conic");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(2, 4)));
    run.input(dn::Input::picked(P(4, 0)));
    run.input(dn::Input::typed("0.6"));
    CHECK(doc.objects().size() == 1);
    run.typed("Undo");
    CHECK(doc.objects().empty());
    // Escape at each command's last step adds nothing; options changed before it are not kept.
    run.typed("Parabola");
    run.input(dn::Input::typed("OneSide"));
    run.input(dn::Input::picked(P(0, 1)));
    run.input(dn::Input::picked(P(0, 5)));
    run.input(dn::Input::escape());
    run.typed("Parabola3Pt");
    run.input(dn::Input::picked(P(-4, 0)));
    run.input(dn::Input::picked(P(0, 4)));
    run.input(dn::Input::escape());
    run.typed("Hyperbola");
    run.input(dn::Input::typed("BothSides"));
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 0)));
    run.input(dn::Input::typed("3"));
    run.input(dn::Input::escape());
    CHECK(doc.objects().empty());
    run.typed("Parabola");
    CHECK(run.promptLine().find("OneSide=No") != std::string::npos);
    run.input(dn::Input::escape());
    run.typed("Hyperbola");  // Yes, kept from the finished run above, not changed by the Escape
    CHECK(run.promptLine().find("BothSides=Yes") != std::string::npos);
    run.input(dn::Input::escape());
}

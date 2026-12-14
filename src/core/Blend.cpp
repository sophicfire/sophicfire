// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Blend.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {

// The point at an end, the direction leaving the curve there, and the curvature vector.
struct EndFrame {
    ON_3dPoint p;
    ON_3dVector out, k;
};

EndFrame frameOf(const BlendEnd& e)
{
    const ON_Curve& c = *e.curve;
    const double t = e.atEnd ? c.Domain().Max() : c.Domain().Min();
    ON_3dPoint p;
    ON_3dVector d1, d2;
    // Evaluated from inside the curve (so a kink at a polycurve's joint does not count).
    c.Ev2Der(t, p, d1, d2, e.atEnd ? -1 : 1);
    ON_3dVector T, K;
    ON_EvCurvature(d1, d2, T, K);
    return {p, e.atEnd ? T : -T, K};
}

}  // namespace

int blendDegree(Continuity a, Continuity b)
{
    const auto most = std::max(a, b);
    return most == Continuity::Position ? 1 : most == Continuity::Tangency ? 3 : 5;
}

std::vector<ON_3dPoint> blendControlPoints(const BlendFrame& A, const BlendFrame& B)
{
    const double d = A.p.DistanceTo(B.p);
    if (d <= ON_ZERO_TOLERANCE * (1 + A.p.DistanceTo(ON_3dPoint::Origin))) return {};
    const int n = blendDegree(A.continuity, B.continuity);
    std::vector<ON_3dPoint> cv(size_t(n + 1));
    cv[0] = A.p;
    cv[size_t(n)] = B.p;
    // The control points next to each end: along the curve's direction there (Tangency), and the next
    // one off it so the bending matches (Curvature); on the straight line between the ends (Position).
    auto side = [&](const BlendFrame& f, const ON_3dPoint& other, int i1, int i2) {
        const ON_3dVector chord = (other - f.p) / n;
        if (f.continuity == Continuity::Position) {
            cv[size_t(i1)] = f.p + chord;
            if (i2 >= 0) cv[size_t(i2)] = f.p + 2 * chord;
            return;
        }
        const double len = f.bulge * d / n;
        cv[size_t(i1)] = f.p + len * f.out;
        if (i2 < 0) return;
        ON_3dPoint p2 = f.p + 2 * len * f.out;
        if (f.continuity == Continuity::Curvature) {
            // Curvature at a Bezier end: (n - 1) / n * h / len^2, h the second point's distance off the
            // tangent towards the centre.
            p2 = p2 + (double(n) / (n - 1)) * len * len * f.k;
        }
        cv[size_t(i2)] = p2;
    };
    if (n == 3) {
        side(A, B.p, 1, -1);
        side(B, A.p, 2, -1);
    } else if (n == 5) {
        side(A, B.p, 1, 2);
        side(B, A.p, 4, 3);
    }
    return cv;
}

std::unique_ptr<ON_NurbsCurve> blendCurves(const BlendEnd& a, const BlendEnd& b, std::string& why)
{
    const EndFrame A = frameOf(a), B = frameOf(b);
    const std::vector<ON_3dPoint> cv = blendControlPoints({A.p, A.out, A.k, a.continuity, a.bulge}, {B.p, B.out, B.k, b.continuity, b.bulge});
    if (cv.empty()) {
        why = "The two ends are at the same place; there is nothing to blend.";
        return nullptr;
    }
    const int n = int(cv.size()) - 1;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, n + 1, n + 1);
    for (int k = 0; k < n; ++k) c->SetKnot(k, 0);
    for (int k = n; k < 2 * n; ++k) c->SetKnot(k, 1);
    for (int i = 0; i <= n; ++i) c->SetCV(i, cv[size_t(i)]);
    if (!c->IsValid()) {
        why = "The blend could not be made.";
        return nullptr;
    }
    return c;
}

}  // namespace dn

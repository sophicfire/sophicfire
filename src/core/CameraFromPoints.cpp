// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CameraFromPoints.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/ViewImages.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Frame {
    ON_3dPoint eye;
    ON_3dVector d, u;  // direction and up (unit, square)
    double f = 1;
};

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// The frame turned by the rotation vector w (Rodrigues).
Frame turned(const Frame& base, const ON_3dVector& w)
{
    Frame out = base;
    const double a = w.Length();
    if (a > 1e-15) {
        out.d.Rotate(a, w / a);
        out.u.Rotate(a, w / a);
    }
    out.d = unit(out.d);
    out.u = unit(out.u - (out.u * out.d) * out.d);
    return out;
}

// Pixels of the photo for p; behind the camera: nothing.
std::optional<ON_2dPoint> project(const Frame& c, double cx, double cy, const ON_3dPoint& p)
{
    const ON_3dVector v = p - c.eye;
    const double z = v * c.d;
    if (!(z > 1e-12)) return std::nullopt;
    const ON_3dVector r = ON_CrossProduct(c.d, c.u);
    return ON_2dPoint(cx + c.f * (v * r) / z, cy - c.f * (v * c.u) / z);
}

// Solves the n x n system a x = b (a overwritten); false when singular.
bool solve(std::vector<double>& a, std::vector<double>& b, int n)
{
    for (int k = 0; k < n; ++k) {
        int piv = k;
        for (int i = k + 1; i < n; ++i)
            if (std::abs(a[size_t(i * n + k)]) > std::abs(a[size_t(piv * n + k)])) piv = i;
        if (std::abs(a[size_t(piv * n + k)]) < 1e-300) return false;
        if (piv != k) {
            for (int j = 0; j < n; ++j) std::swap(a[size_t(k * n + j)], a[size_t(piv * n + j)]);
            std::swap(b[size_t(k)], b[size_t(piv)]);
        }
        for (int i = k + 1; i < n; ++i) {
            const double m = a[size_t(i * n + k)] / a[size_t(k * n + k)];
            for (int j = k; j < n; ++j) a[size_t(i * n + j)] -= m * a[size_t(k * n + j)];
            b[size_t(i)] -= m * b[size_t(k)];
        }
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = b[size_t(i)];
        for (int j = i + 1; j < n; ++j) s -= a[size_t(i * n + j)] * b[size_t(j)];
        b[size_t(i)] = s / a[size_t(i * n + i)];
    }
    return true;
}

}  // namespace

double lensForPhotoFocal(double focal, double imageWidth, double imageHeight, double viewWidth, double viewHeight)
{
    const double vw = viewWidth > 0 ? viewWidth : imageWidth, vh = viewHeight > 0 ? viewHeight : imageHeight;
    const auto r = fittedRect(imageWidth, imageHeight, vw, vh);
    return 24.0 * focal * (r[2] / imageWidth) / std::min(vw, vh);
}

double photoFocalForLens(double lens, double imageWidth, double imageHeight, double viewWidth, double viewHeight)
{
    const double one = lensForPhotoFocal(1.0, imageWidth, imageHeight, viewWidth, viewHeight);
    return one > 0 ? lens / one : 0;
}

ON_2dPoint projectToPhoto(const ON_3dPoint& eye, const ON_3dVector& direction, const ON_3dVector& up, double focal, double imageWidth,
                          double imageHeight, const ON_3dPoint& p)
{
    Frame c{eye, unit(direction), unit(up - (up * unit(direction)) * unit(direction)), focal};
    const auto q = project(c, imageWidth / 2, imageHeight / 2, p);
    return q ? *q : ON_2dPoint::UnsetPoint;
}

PointPairCamera cameraFromPointPairs(const std::vector<ON_3dPoint>& model, const std::vector<ON_2dPoint>& pixels, double imageWidth,
                                     double imageHeight, double viewWidth, double viewHeight, std::optional<double> lens)
{
    PointPairCamera out;
    const size_t n = std::min(model.size(), pixels.size());
    if (model.size() != pixels.size()) {
        out.why = "points and pixels differ in number (" + std::to_string(model.size()) + " and " + std::to_string(pixels.size()) + ")";
        return out;
    }
    if (!(imageWidth > 0) || !(imageHeight > 0)) {
        out.why = "the photo's size is needed (image_size=[width, height])";
        return out;
    }
    const size_t least = lens ? 3 : 4;
    if (n < least) {
        out.why = "give at least " + std::to_string(least) + " pairs (" + (lens ? "with the lens given" : "4 without the lens, 3 with it") +
                  "); 6 or more spread over the object's depth solve it well";
        return out;
    }
    const double cx = imageWidth / 2, cy = imageHeight / 2;
    ON_3dPoint C(0, 0, 0);
    ON_2dPoint P(0, 0);
    for (size_t i = 0; i < n; ++i) C = C + model[i] / double(n), P = P + pixels[i] / double(n);
    double s3 = 0, s2 = 0;
    for (size_t i = 0; i < n; ++i) s3 += C.DistanceTo(model[i]) * C.DistanceTo(model[i]), s2 += P.DistanceTo(pixels[i]) * P.DistanceTo(pixels[i]);
    s3 = std::sqrt(s3 / double(n)), s2 = std::sqrt(s2 / double(n));
    if (!(s3 > 0) || !(s2 > 0)) {
        out.why = "the points (or the pixels) all lie at one place";
        return out;
    }
    const std::optional<double> fixedFocal = lens ? std::optional<double>(photoFocalForLens(*lens, imageWidth, imageHeight, viewWidth, viewHeight))
                                                  : std::nullopt;
    const int np = fixedFocal ? 6 : 7;
    // Parameters: the eye's move (in units of `scale`), a rotation vector, log of the focal length's change.
    auto apply = [&](const Frame& base, const std::array<double, 7>& x, double scale) {
        Frame c = turned(base, ON_3dVector(x[3], x[4], x[5]));
        c.eye = base.eye + scale * ON_3dVector(x[0], x[1], x[2]);
        c.f = fixedFocal ? *fixedFocal : base.f * std::exp(x[6]);
        return c;
    };
    const double behind = 10 * (imageWidth + imageHeight);
    auto residuals = [&](const Frame& c, std::vector<double>& r) {
        r.assign(2 * n, 0);
        for (size_t i = 0; i < n; ++i) {
            const auto q = project(c, cx, cy, model[i]);
            if (!q) {
                r[2 * i] = r[2 * i + 1] = behind;
                continue;
            }
            r[2 * i] = q->x - pixels[i].x, r[2 * i + 1] = q->y - pixels[i].y;
        }
    };
    auto cost = [](const std::vector<double>& r) {
        double s = 0;
        for (double v : r) s += v * v;
        return s;
    };
    // Levenberg-Marquardt from one start.
    auto refine = [&](Frame base, double scale) {
        std::array<double, 7> x{};
        std::vector<double> r, r2;
        residuals(base, r);
        double c0 = cost(r), lambda = 1e-3;
        for (int it = 0; it < 200; ++it) {
            const Frame now = apply(base, x, scale);
            residuals(now, r);
            c0 = cost(r);
            std::vector<double> J(2 * n * size_t(np));
            for (int k = 0; k < np; ++k) {
                std::array<double, 7> y = x;
                const double h = 1e-6;
                y[size_t(k)] += h;
                residuals(apply(base, y, scale), r2);
                for (size_t i = 0; i < 2 * n; ++i) J[i * size_t(np) + size_t(k)] = (r2[i] - r[i]) / h;
            }
            std::vector<double> A(size_t(np * np), 0), g(size_t(np), 0);
            for (size_t i = 0; i < 2 * n; ++i)
                for (int a = 0; a < np; ++a) {
                    g[size_t(a)] -= J[i * size_t(np) + size_t(a)] * r[i];
                    for (int b = 0; b < np; ++b) A[size_t(a * np + b)] += J[i * size_t(np) + size_t(a)] * J[i * size_t(np) + size_t(b)];
                }
            bool better = false;
            for (int tries = 0; tries < 12 && !better; ++tries) {
                std::vector<double> M = A, step = g;
                for (int a = 0; a < np; ++a) M[size_t(a * np + a)] += lambda * std::max(A[size_t(a * np + a)], 1e-12);
                if (!solve(M, step, np)) {
                    lambda *= 10;
                    continue;
                }
                std::array<double, 7> y = x;
                for (int a = 0; a < np; ++a) y[size_t(a)] += step[size_t(a)];
                residuals(apply(base, y, scale), r2);
                const double c1 = cost(r2);
                if (c1 < c0) {
                    better = true;
                    const double gain = c0 - c1;
                    x = y;
                    lambda = std::max(lambda / 3, 1e-12);
                    if (gain < 1e-14 * std::max(c0, 1e-30)) it = 1000;
                } else {
                    lambda *= 8;
                }
            }
            if (!better) break;
            // Fold the step into the base now and then (keeps the rotation vector small).
            if (it % 10 == 9) base = apply(base, x, scale), x = {};
        }
        base = apply(base, x, scale);
        residuals(base, r);
        return std::make_pair(base, cost(r));
    };
    Frame best;
    double bestCost = ON_DBL_MAX;
    const int dirs = 64;
    const double fovs[] = {10, 20, 35, 55, 80};
    for (int k = 0; k < dirs; ++k) {
        // Directions spread over the sphere (Fibonacci).
        const double z = 1 - 2 * (k + 0.5) / dirs, rr = std::sqrt(std::max(0.0, 1 - z * z)), phi = k * kPi * (3 - std::sqrt(5.0));
        const ON_3dVector d(rr * std::cos(phi), rr * std::sin(phi), z);
        ON_3dVector u = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * d) * d;
        if (!u.Unitize()) u = unit(ON_3dVector::YAxis - (ON_3dVector::YAxis * d) * d);
        for (double fov : fovs) {
            if (fixedFocal && fov != fovs[0]) break;
            const double f = fixedFocal ? *fixedFocal : (imageWidth / 2) / std::tan(fov * kPi / 360);
            const double D = f * s3 / s2;
            Frame start{C - D * d, d, u, f};
            // Centre the start on the pixels' middle: the camera turned so the points' middle shows where the pixels' do.
            start.d = unit(start.d - ((P.x - cx) / f) * ON_CrossProduct(d, u) + ((P.y - cy) / f) * u);
            start.u = unit(start.u - (start.u * start.d) * start.d);
            const auto [c, value] = refine(start, D);
            if (value < bestCost) bestCost = value, best = c;
        }
    }
    if (!(bestCost < ON_DBL_MAX)) {
        out.why = "no camera was found";
        return out;
    }
    std::vector<double> r;
    residuals(best, r);
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const double m = std::hypot(r[2 * i], r[2 * i + 1]);
        out.misses.push_back(m);
        sum += m * m;
        if (m > out.worst || out.worstPair < 0) out.worst = m, out.worstPair = int(i);
    }
    out.rms = std::sqrt(sum / double(n));
    out.eye = best.eye;
    out.direction = best.d;
    out.up = best.u;
    out.target = best.eye + ((C - best.eye) * best.d) * best.d;
    out.focal = best.f;
    out.lens = lensForPhotoFocal(best.f, imageWidth, imageHeight, viewWidth, viewHeight);
    out.angleWide = 2 * std::atan(imageWidth / 2 / best.f) * 180 / kPi;
    out.angleHigh = 2 * std::atan(imageHeight / 2 / best.f) * 180 / kPi;
    ON_3dVector right0 = ON_CrossProduct(best.d, ON_3dVector::ZAxis);
    if (right0.Unitize()) {
        const ON_3dVector up0 = ON_CrossProduct(right0, best.d);
        out.roll = std::atan2(-(best.u * right0), best.u * up0) * 180 / kPi;
        if (std::abs(out.roll) < 1e-9) out.roll = 0;
    }
    for (size_t i = 0; i < n; ++i)
        if (!project(best, cx, cy, model[i])) {
            out.why = "point " + std::to_string(i + 1) + " lies behind the camera found: the pairs do not agree (read the pixels again)";
            return out;
        }
    out.ok = true;
    return out;
}

}  // namespace dn

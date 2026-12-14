// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Shadows.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {
ShadowSettings& state()
{
    static ShadowSettings s;
    return s;
}
}  // namespace

const ShadowSettings& shadowSettings() { return state(); }

void setShadowSettings(const ShadowSettings& s)
{
    if (state() == s) return;
    state() = s;
    if (shadowSettingsChanged()) shadowSettingsChanged()();
}

std::function<void()>& shadowSettingsChanged()
{
    static std::function<void()> f;
    return f;
}

bool zoneFits(double longitude, double timeZone, double hours)
{
    return std::abs(std::remainder(longitude / 15 - timeZone, 24.0)) <= hours;  // round the date line too
}

void setLongitude(ShadowSettings& s, double longitude)
{
    s.longitude = longitude;
    if (!zoneFits(longitude, s.timeZone, 1.5)) s.timeZone = std::round(longitude / 15);
}

std::optional<ON_3dVector> sunDirection(const ShadowSettings& s, double* az, double* alt)
{
    ON_SunEngine sun(ON_SunEngine::Accuracy::Minimum);
    sun.SetLatitude(std::clamp(s.latitude, -90.0, 90.0));
    sun.SetLongitude(std::clamp(s.longitude, -180.0, 180.0));
    sun.SetTimeZoneHours(std::clamp(s.timeZone, -12.0, 14.0));
    sun.SetDaylightSavingMinutes(0);
    sun.SetLocalDateTime(s.year, std::clamp(s.month, 1, 12), std::clamp(s.day, 1, 31), std::clamp(s.hours, 0.0, 23.999));
    const double a = sun.Azimuth(), h = sun.Altitude();
    if (az) *az = a;
    if (alt) *alt = h;
    if (!(h > 0.5)) return std::nullopt;
    const double ar = a * ON_PI / 180.0, hr = h * ON_PI / 180.0;
    ON_3dVector d(std::sin(ar) * std::cos(hr), std::cos(ar) * std::cos(hr), std::sin(hr));
    d.Unitize();
    return d;
}

ON_Xform sunClip(const ON_3dVector& toSun, const ON_BoundingBox& casters, bool ground)
{
    ON_3dVector z = toSun;
    z.Unitize();
    ON_3dVector x = ON_CrossProduct(ON_3dVector::ZAxis, z);
    if (!x.Unitize()) x = ON_3dVector::XAxis;
    const ON_3dVector y = ON_CrossProduct(z, x);
    std::vector<ON_3dPoint> pts;
    ON_3dPoint c[8];
    casters.GetCorners(c);
    for (const ON_3dPoint& p : c) {
        pts.push_back(p);
        // Where its shadow falls on the ground.
        if (ground && z.z > 1e-3 && p.z > 0) pts.push_back(p - (p.z / z.z) * z);
    }
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (const ON_3dPoint& p : pts) {
        const ON_3dVector v(p);
        const double q[3] = {v * x, v * y, v * z};
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], q[k]), hi[k] = std::max(hi[k], q[k]);
    }
    const double pad = 0.02 * std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6});
    for (int k = 0; k < 3; ++k) lo[k] -= pad, hi[k] += pad;
    ON_Xform m = ON_Xform::IdentityTransformation;
    const ON_3dVector ax[3] = {x, y, z};
    for (int r = 0; r < 2; ++r) {
        const double s = 2.0 / (hi[r] - lo[r]);
        for (int k = 0; k < 3; ++k) m.m_xform[r][k] = s * ax[r][k];
        m.m_xform[r][3] = -s * 0.5 * (hi[r] + lo[r]);
    }
    // Depth: the side nearest the sun (largest along z) at -1.
    const double s = -2.0 / (hi[2] - lo[2]);
    for (int k = 0; k < 3; ++k) m.m_xform[2][k] = s * z[k];
    m.m_xform[2][3] = -s * hi[2] - 1.0;
    m.m_xform[3][0] = m.m_xform[3][1] = m.m_xform[3][2] = 0;
    m.m_xform[3][3] = 1;
    return m;
}

}  // namespace dn
